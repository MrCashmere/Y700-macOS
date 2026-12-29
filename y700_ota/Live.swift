// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026 chenyuhao0628 and contributors.
// Derived from tools/EldenOta/elden-ota.swift (63bb0b66).
// The CLI never allocates a partition, edits login settings, or invokes a reboot.
import Foundation
import Darwin
import IOKit
import IOKit.pwr_mgt

let leaseKey = "machdep.elden_esp_rw_lease"
let renewKey = "machdep.elden_esp_rw_renew"
let minimumWriteBudget: Int32 = 30

enum LeaseAction {
    case acquire, renew, revoke
    var key: String { self == .renew ? renewKey : leaseKey }
    var seconds: Int32 { self == .revoke ? 0 : 180 }
}

func command(_ path: String, _ arguments: [String]) throws -> Data {
    let process = Process(), output = Pipe()
    process.executableURL = URL(fileURLWithPath:path)
    process.arguments = arguments
    process.environment = ["PATH":"/usr/bin:/usr/sbin:/bin:/sbin", "LC_ALL":"C"]
    process.standardInput = FileHandle.nullDevice
    process.standardOutput = output
    process.standardError = FileHandle.standardError
    try process.run()
    let data = output.fileHandleForReading.readDataToEndOfFile()
    process.waitUntilExit()
    guard process.terminationReason == .exit && process.terminationStatus == 0 else {
        throw Refusal("\(path) \(arguments.first ?? "") failed (\(process.terminationStatus))")
    }
    return data
}

func leaseRemaining() throws -> Int32 {
    var n: Int32 = 0, length = MemoryLayout<Int32>.size
    try require(sysctlbyname(leaseKey,&n,&length,nil,0) == 0 && length == 4 && (0...180).contains(n),
                "ESP write lease unavailable")
    return n
}

func renewalAvailable() throws -> Bool {
    var n: Int32 = 0, length = MemoryLayout<Int32>.size
    if sysctlbyname(renewKey,&n,&length,nil,0) != 0 {
        if errno == ENOENT { return false }
        throw osError("query ESP renewal support")
    }
    try require(length == 4 && (0...180).contains(n), "invalid ESP renewal response")
    return true
}

func registry(_ node: io_registry_entry_t, _ name: String) -> Any? {
    IORegistryEntryCreateCFProperty(node,name as CFString,kCFAllocatorDefault,0)?.takeRetainedValue()
}

struct LiveDisk: Equatable, EspVolume {
    let bsd: String
    let espFirst, espBlocks, nvramFirst, nvramBlocks, macosFirst, macosBlocks, seed: UInt64
    let bootAttempts, macosAttempts, guardValid: UInt64
    let canRenew: Bool

    var path: String { "/dev/"+bsd }
    var rawPath: String { "/dev/r"+bsd }

    func checkGeometry() throws {
        try require(bsd.range(of:"^disk[0-9]+$",options:.regularExpression) != nil,
                    "invalid whole ESP device")
        try require(espFirst >= 6_000_000 && espFirst < 16_777_216 && espFirst % 2048 == 0
                    && espBlocks == 262144 && nvramFirst == espFirst+espBlocks
                    && nvramBlocks == 2048 && macosFirst == nvramFirst+nvramBlocks
                    && macosBlocks <= UInt32.max && diskSizes.contains(seed),
                    "unsupported ESP, NVRAM or system geometry")
        let pages = seed/4096
        try require(macosBlocks >= 1+(pages+32767)/32768+pages, "system store too small")
    }

    func allowWrite(rollback: Bool) throws {
        try checkGeometry()
        // DarwinLoader latches boot_bin at 2 on PREV. It never records a
        // first primary attempt with macOS > 1, nor boot_bin > 2.
        try require(guardValid == 1 && (1...255).contains(macosAttempts)
                    && (bootAttempts == 2 || (bootAttempts == 1 && macosAttempts == 1)),
                    "missing or inconsistent boot guard evidence")
        if !rollback {
            try require(bootAttempts == 1 && macosAttempts == 1,
                        "ambiguous or fallback boot, refusing to overwrite PREV")
        }
    }

    static func discover() throws -> LiveDisk { try currentMedia().disk }

    static func currentMedia() throws -> (disk: LiveDisk, writable: Bool) {
        var it: io_iterator_t = 0
        guard let matching = IOServiceMatching("EldenEspDisk"),
              IOServiceGetMatchingServices(kIOMainPortDefault,matching,&it) == KERN_SUCCESS
        else { throw Refusal("no ESP service list") }
        defer { IOObjectRelease(it) }
        let svc = IOIteratorNext(it)
        try require(svc != 0, "missing local EldenEspDisk, install the TM02 OTA kernel first")
        defer { IOObjectRelease(svc) }
        let second = IOIteratorNext(it)
        if second != 0 { IOObjectRelease(second); throw Refusal("ambiguous ESP device") }
        try require(registry(svc,"Y700EspProfile") as? String == profile, "foreign ESP driver")
        func number(_ key: String) throws -> UInt64 {
            guard let value = registry(svc,key) as? NSNumber else { throw Refusal("missing \(key)") }
            return value.uint64Value
        }
        var children: io_iterator_t = 0
        try require(IORegistryEntryCreateIterator(svc,kIOServicePlane,IOOptionBits(kIORegistryIterateRecursively),
                    &children) == KERN_SUCCESS, "ESP descendants unavailable")
        defer { IOObjectRelease(children) }
        var media: [(String,Bool)] = []
        while true {
            let child = IOIteratorNext(children)
            if child == 0 { break }
            defer { IOObjectRelease(child) }
            guard IOObjectConformsTo(child,"IOMedia") != 0 else { continue }
            guard let name = registry(child,"BSD Name") as? String,
                  registry(child,"Whole") as? Bool == true,
                  let writable = registry(child,"Writable") as? Bool,
                  (registry(child,"Size") as? NSNumber)?.uint64Value == 1<<30,
                  (registry(child,"Preferred Block Size") as? NSNumber)?.uint64Value == 4096
            else { throw Refusal("unexpected media below ESP service") }
            media.append((name,writable))
        }
        try require(media.count == 1 && IOIteratorIsValid(children) != 0, "missing or ambiguous ESP media")
        let disk = try LiveDisk(bsd:media[0].0,espFirst:number("EldenEspFirstLba"),espBlocks:number("EldenEspBlocks"),
                    nvramFirst:number("Y700NvramFirstLba"),nvramBlocks:number("Y700NvramBlocks"),
                    macosFirst:number("Y700MacosFirstLba"),macosBlocks:number("Y700MacosBlocks"),
                    seed:number("Y700DiskBytes"),bootAttempts:number("Y700BootAttempts"),
                    macosAttempts:number("Y700MacosAttempts"),guardValid:number("Y700GuardValid"),canRenew:renewalAvailable())
        try disk.checkGeometry()
        return (disk,media[0].1)
    }

    func mountPath() throws -> String? {
        try require(try LiveDisk.discover() == self, "ESP device changed")
        let data = try command("/usr/sbin/diskutil",["info","-plist",path])
        guard let info = try PropertyListSerialization.propertyList(from:data,format:nil) as? [String:Any],
              info["DeviceIdentifier"] as? String == bsd, info["DeviceNode"] as? String == path
        else { throw Refusal("ESP device name mismatch") }
        if let point = info["MountPoint"] as? String, !point.isEmpty {
            try require(info["FilesystemType"] as? String == "msdos" && point.hasPrefix("/"),
                        "unexpected ESP filesystem")
            return URL(fileURLWithPath:point,isDirectory:true).resolvingSymlinksInPath().path
        }
        try require(info["Mounted"] as? Bool != true, "mounted ESP lacks mount point")
        return nil
    }

    func inspectMount(_ point: String, writable: Bool) throws {
        var meta = statfs()
        guard statfs(point,&meta) == 0 else { throw osError("statfs") }
        // diskutil identifies the filesystem. FSKit may expose its transport
        // rather than "msdos" in f_fstypename. Validate this mount's root and mode.
        let actual = withUnsafeBytes(of:meta.f_mntonname) { String(decoding:$0.prefix { $0 != 0 },as:UTF8.self) }
        try require(URL(fileURLWithPath:actual,isDirectory:true).resolvingSymlinksInPath().path == point
                    && ((meta.f_flags & UInt32(MNT_RDONLY)) == 0) == writable, "unexpected FAT mount mode or path")
    }

    func fsck() throws {
        try require(try mountPath() == nil, "refusing fsck on mounted ESP")
        _ = try command("/sbin/fsck_msdos",["-n",rawPath])
    }

    func unmount() throws {
        _ = try command("/usr/sbin/diskutil",["unmount",path])
        try require(try mountPath() == nil, "ESP remained mounted")
    }

    func mount(at point: String, writable: Bool) throws {
        let args = ["mount"] + (writable ? [] : ["readOnly"]) + ["-mountPoint",point,path]
        _ = try command("/usr/sbin/diskutil",args)
    }
    func lease() throws -> Int32 { try leaseRemaining() }
    func request(_ action: LeaseAction) throws {
        var seconds = action.seconds
        guard sysctlbyname(action.key,nil,nil,&seconds,MemoryLayout<Int32>.size) == 0 else {
            throw osError("ESP lease \(action)")
        }
    }
    func acknowledge(_ action: LeaseAction) throws {
        let seconds = action.seconds
        let remaining = try lease()
        try require(seconds == 0 ? remaining == 0 : remaining >= seconds-3, "ESP lease readback failed")
        // IOMedia can acknowledge a mode change after the sysctl completes.
        // Do not mount, renew or start postflight before both agree.
        try awaitMediaMode(writable:seconds != 0, probe:Self.currentMedia, pause:{ usleep(50_000) })
    }
    func awaitMediaMode(writable: Bool, probe: () throws -> (disk:LiveDisk,writable:Bool),
                        pause: () -> Void) throws {
        for attempt in 0..<40 {
            if attempt > 0 { pause() }
            if let observed = try? probe() {
                try require(observed.disk == self, "ESP device changed with lease")
                if observed.writable == writable { return }
            }
        }
        throw Refusal("IOMedia did not confirm ESP access mode")
    }

    func flushVolume() { sync() }
}

protocol EspVolume {
    func mountPath() throws -> String?
    func inspectMount(_ point: String, writable: Bool) throws
    func mount(at point: String, writable: Bool) throws
    func unmount() throws
    func fsck() throws
    func lease() throws -> Int32
    var canRenew: Bool { get }
    func request(_ action: LeaseAction) throws
    func acknowledge(_ action: LeaseAction) throws
    func flushVolume()
}

extension EspVolume {
    func checkReadMount(at point: String) throws {
        try require(try mountPath() == point, "read-only mount changed")
        try inspectMount(point,writable:false)
        try require(try lease() == 0, "ESP write lease changed during readback")
    }

    func checkFilesystem() throws {
        // An outside grant or a remount invalidates the offline check.
        func idle() throws {
            try require(try mountPath() == nil && lease() == 0, "ESP must be unmounted and unleased for fsck")
        }
        try idle()
        try fsck()
        try idle()
    }

    func checkAccess(at point: String, minimum: Int32 = minimumWriteBudget) throws {
        try require(try mountPath() == point, "mount lost")
        try inspectMount(point,writable:true)
        try require(try lease() >= minimum, "ESP lease lost or insufficient time remaining")
    }

    func renew(at point: String) throws {
        // A read/check followed by a fresh grant is unsafe if suspend occurs
        // between them. PK02 gets a single lease for the whole transaction.
        if !canRenew { try checkAccess(at:point); return }
        try checkAccess(at:point,minimum:1)
        try request(.renew)
        try acknowledge(.renew)
    }

    // diskutil handles FSKit on 27.3. Never force-unmount and never recursively
    // remove the mount directory, including on an interrupted unmount.
    func mounted<T>(writable: Bool, parent: String = "/private/var/run", body: (BootFiles) throws -> T) throws -> T {
        try require(try lease() == 0, "ESP lease in use")
        if let point = try mountPath() {
            try checkReadMount(at:point)
            if !writable {
                let result = try body(BootFiles(root:URL(fileURLWithPath:point,isDirectory:true)))
                try checkReadMount(at:point)
                return result
            }
            try unmount()
        }
        let base = parent+"/y700-ota-"+UUID().uuidString
        guard mkdir(base,0o700) == 0 else { throw osError("mount directory") }
        defer { _ = rmdir(base) }
        if writable { try checkFilesystem() }
        var attemptedMount = false, acquired = false
        let result = Result<T,Error> {
            if writable {
                try request(.acquire)
                acquired = true
                try acknowledge(.acquire)
            }
            attemptedMount = true
            try mount(at:base,writable:writable)
            try require(try mountPath() == base, "diskutil did not mount the requested ESP")
            try inspectMount(base,writable:writable)
            try require(try writable ? lease() >= minimumWriteBudget : lease() == 0,
                        "unexpected lease after mount")
            return try body(BootFiles(root:URL(fileURLWithPath:base,isDirectory:true)))
        }
        var cleanup: [String] = []
        if attemptedMount {
            do {
                if let point = try mountPath() {
                    try require(point == base, "mount changed")
                    if writable {
                        // Never re-arm a timed-out or sleep-revoked lease, including
                        // in error cleanup. Still attempt unmount and revocation.
                        do {
                            let seconds = try lease()
                            try require(seconds > 0, "lease expired before unmount")
                            if seconds < minimumWriteBudget, case .success = result { try renew(at:base) }
                        } catch { cleanup.append("flush lease: \(error)") }
                        flushVolume()
                        // A sleep or timeout while sync() was blocked must not
                        // be hidden by the subsequent unconditional revoke.
                        do { try checkAccess(at:base,minimum:1) }
                        catch { cleanup.append("after flush: \(error)") }
                        try require(try mountPath() == base, "mount changed during flush")
                    } else {
                        try inspectMount(base,writable:false)
                        do { try require(try lease() == 0, "lease changed during readback") }
                        catch { cleanup.append("readback: \(error)") }
                    }
                    do { try unmount() }
                    catch {
                        // Only retry cleanup for our own, unchanged mount.
                        // Preserve the original error even if the retry works.
                        cleanup.append("unmount: \(error)")
                        if try mountPath() == base {
                            try inspectMount(base,writable:writable)
                            try require(try writable ? lease() > 0 : lease() == 0,
                                        "lease changed before unmount retry")
                            try unmount()
                        }
                    }
                    try require(try mountPath() == nil, "ESP remounted during cleanup")
                    try require(try writable ? lease() > 0 : lease() == 0,
                                "ESP lease changed during unmount")
                } else if case .success = result {
                    cleanup.append("ESP unexpectedly unmounted")
                }
            } catch { cleanup.append("unmount: \(error)") }
        }
        if acquired {
            do {
                try request(.revoke)
                try acknowledge(.revoke)
            } catch { cleanup.append("revoke: \(error)") }
            if cleanup.isEmpty {
                do { try checkFilesystem() } catch { cleanup.append("filesystem: \(error)") }
            }
        }
        if !cleanup.isEmpty {
            if case .failure(let error) = result { cleanup.insert(String(describing:error),at:0) }
            throw Refusal("ESP cleanup failed: "+cleanup.joined(separator:", "))
        }
        return try result.get()
    }
}

func checkSystem() throws {
    let os = ProcessInfo.processInfo.operatingSystemVersion
    try require(os.majorVersion == 27 && os.minorVersion == 3, "requires macOS 27.3")
    let chosen = IORegistryEntryFromPath(kIOMainPortDefault,"IODeviceTree:/chosen")
    try require(chosen != 0, "missing chosen node")
    defer { IOObjectRelease(chosen) }
    guard let fw = registry(chosen,"system-firmware-version") as? Data,
          validFirmware(try fw.cstring()) else { throw Refusal("unsupported running firmware") }
    let agent = "/System/Library/LaunchAgents/org.erhai.boot-healthy.plist"
    let plist = try regularBytes(URL(fileURLWithPath:agent),maximum:64*1024)
    let tool = "/opt/erhai/bin/boot-switch"
    guard let job = try PropertyListSerialization.propertyList(from:plist,format:nil) as? [String:Any],
          job["Label"] as? String == "org.erhai.boot-healthy",
          job["RunAtLoad"] as? Bool == true, job["Disabled"] as? Bool != true,
          job["ProgramArguments"] as? [String] == [tool,"clear-attempts"],
          let sessions = job["LimitLoadToSessionType"] as? [String],
          Set(sessions) == Set(["LoginWindow","Aqua"]), access(tool,X_OK) == 0
    else { throw Refusal("missing or inconsistent boot-healthy agent") }
}

func confirmHealthy() throws {
    var console = stat()
    try require(stat("/dev/console",&console) == 0 && console.st_uid >= 500, "log in to Aqua to confirm boot")
    let svc = IOServiceGetMatchingService(kIOMainPortDefault,IOServiceMatching("ErhaiBootMailbox"))
    try require(svc != 0, "missing ErhaiBootMailbox")
    defer { IOObjectRelease(svc) }
    try require(IORegistryEntrySetCFProperty(svc,"clear-attempts" as CFString,kCFBooleanTrue) == KERN_SUCCESS,
                "ErhaiBootMailbox could not confirm current boot")
}

func powerSafe(_ text: String) -> Bool {
    guard text.contains("AC Power") || text.contains("Battery Power"),
          let token = text.range(of:#"(?<![0-9])[0-9]{1,3}%"#,options:.regularExpression),
          let percent = Int(text[token].dropLast()), (1...100).contains(percent) else { return false }
    return percent >= 50 || text.contains("AC Power")
}
func checkPower() throws {
    let info = try command("/usr/bin/pmset",["-g","batt"])
    try require(powerSafe(String(decoding:info,as:UTF8.self)), "need valid telemetry and AC power or 50% battery")
}

// /var/run is root-owned. A per-boot marker stops a second apply replacing the
// last good backup with an image that has not yet been booted. Rollback remains
// available after an interrupted apply in the same session.
func bootSession() throws -> UUID {
    var uuid = [CChar](repeating:0,count:64), length = uuid.count
    guard sysctlbyname("kern.bootsessionuuid",&uuid,&length,nil,0) == 0,
          length >= 36 && length <= uuid.count,
          let id = UUID(uuidString:String(decoding:uuid.prefix(36).map { UInt8(bitPattern:$0) },as:UTF8.self))
    else { throw Refusal("cannot identify boot session") }
    return id
}

struct SessionFence {
    let marker: String
    init(_ id: UUID, parent: String = "/private/var/run") {
        marker = parent+"/y700-ota-"+id.uuidString+".applied"
    }
    func reserved() throws -> Bool {
        var st = stat()
        if lstat(marker,&st) != 0 {
            guard errno == ENOENT else { throw osError("session marker") }
            return false
        }
        try require(st.st_mode & S_IFMT == S_IFREG && st.st_nlink == 1 && st.st_uid == geteuid()
                    && st.st_size == 0 && st.st_mode & 0o077 == 0, "invalid boot session marker")
        return true
    }
    func check(rollback: Bool) throws {
        if try reserved() {
            try require(rollback, "promotion was reserved in this session, verify both files before reboot")
        }
    }
    func confirmReservation() throws {
        try require(try reserved(), "boot session marker disappeared, inspect both files before reboot")
    }
    func mark(rollback: Bool) throws {
        let fd = open(marker,O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,0o600)
        if fd < 0 && rollback && errno == EEXIST { try confirmReservation(); return }
        guard fd >= 0 else { throw osError("record boot session") }
        guard close(fd) == 0 else { throw osError("close boot session marker") }
        try confirmReservation()
    }
}

func transactionLock(_ path: String = "/private/var/run/y700-ota.lock") throws -> Int32 {
    let fd = open(path,O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC,0o600)
    guard fd >= 0 else { throw osError("update lock") }
    guard flock(fd,LOCK_EX | LOCK_NB) == 0 else {
        close(fd)
        throw Refusal("another ESP inspection or transaction is active")
    }
    return fd
}

enum ImageReport: Equatable {
    case missing, invalid(String), valid(String)
    var summary: String {
        switch self {
        case .missing: return "absent"
        case .invalid(let why): return "invalid: "+why
        case .valid(let hash): return "compatible sha256="+hash
        }
    }
    static func inspect(_ file: URL, seed: UInt64) -> ImageReport {
        var st = stat()
        if lstat(file.path,&st) != 0 {
            return errno == ENOENT ? .missing : .invalid("cannot read metadata")
        }
        do {
            let data = try regularBytes(file,uncached:true)
            try checkBundle(data,ota:true,liveSize:seed)
            return .valid(digest(data))
        } catch { return .invalid(String(describing:error)) }
    }
}

// Inspect both files independently: a zero-length primary must not hide a
// valid rollback copy, and a truncated PREV is not an available fallback.
func describeImages(_ f: BootFiles, seed: UInt64, reserved: Bool = false, report: (String) -> Void) throws {
    let primary = ImageReport.inspect(f.boot,seed:seed)
    let previous = ImageReport.inspect(f.prev,seed:seed)
    report("BOOT.BIN "+primary.summary)
    report("BOOT.PREV.BIN "+previous.summary)
    if case .valid = previous, previous == primary {
        report("PREV is identical to the primary, no distinct earlier version")
    }
    let staged = try FileManager.default.contentsOfDirectory(atPath:f.folder.path).filter {
        $0.utf8.count == 12 && $0.range(of:"^[Yy][BbTt][0-9A-Fa-f]{6}[.][Tt][Mm][Pp]$",options:.regularExpression) != nil
    }
    if !staged.isEmpty {
        report("Found \(staged.count) possible leftover staging entries, ignored by the loader and updater")
    }
    guard case .valid = primary else { throw Refusal("primary missing or invalid, inspect PREV above") }
    if case .invalid = previous { throw Refusal("invalid PREV, automatic recovery unavailable") }
    try require(!reserved || previous != .missing, "promotion reserved but PREV is missing, recovery unavailable")
}

func status() throws {
    let d = try LiveDisk.discover()
    print("ESP \(d.path) LBA=\(d.espFirst) blocks=\(d.espBlocks) seed=\(d.seed) lease=\(try leaseRemaining())s")
    print(d.canRenew ? "ESP renewal: separate active-only interface" : "ESP lease: single 180s window, no renewal")
    print("Guard at startup valid=\(d.guardValid) boot=\(d.bootAttempts) macOS=\(d.macosAttempts)")
    if d.bootAttempts == 2 {
        print("Retry or fallback boot. Apply is blocked. Rollback requires a verified PREV.")
    }
    try checkSystem()
    let root = try StoreIdentity.discover(d)
    print("Root \(root.media.bsd) bytes=\(root.media.bytes) SHNGSEED2=\(root.seedPrefix)")
    if geteuid() != 0 {
        print("Registry only. Root required to inspect ESP files.")
        try d.allowWrite(rollback:true)
        return
    }
    let lock = try transactionLock()
    defer { close(lock) }
    let reserved = try SessionFence(bootSession()).reserved()
    if reserved {
        print("This boot session reserved a promotion. Check both files before any rollback.")
    }
    try d.mounted(writable:false) { f in
        try f.checkLoader()
        _ = try f.identity()
        try describeImages(f,seed:d.seed,reserved:reserved) { print($0) }
    }
    try d.allowWrite(rollback:true)
}

// A read-only mount need not report any *writable* blocks (f_bavail).
// FAT has no per-user block reservation, so inspect its actual free clusters.
func freeBytes(_ location: URL) throws -> UInt64 {
    var info = statfs()
    guard statfs(location.path,&info) == 0 else { throw osError("ESP capacity") }
    let (free,overflow) = info.f_bfree.multipliedReportingOverflow(by:UInt64(info.f_bsize))
    try require(!overflow && info.f_bsize > 0 && free <= 1<<30, "invalid ESP free space")
    return free
}

func makePlan(_ f: BootFiles, newImage: Data?, expected: String, seed: UInt64,
              capacity: () throws -> UInt64) throws -> Transaction? {
    let identity = try f.identity()
    let target = try newImage ?? regularBytes(f.prev,uncached:true)
    try require(digest(target) == expected, "target SHA-256 mismatch")
    try checkBundle(target,ota:true,liveSize:seed)
    let current = newImage == nil ? try f.primaryState() : nil
    if current == .present(expected) {
        try verifiedReadback(f.prev,expected:expected)
        return nil
    }
    var before: Data?
    var previous: PrimaryState?
    if newImage != nil {
        previous = try f.previousState()
        let boot = try regularBytes(f.boot,uncached:true)
        try checkBundle(boot,ota:true,liveSize:seed)
        before = boot
    }
    return try Transaction(before:before,target:target,identity:identity,expected:expected,free:capacity(),
                           rollbackPrimary:current,previous:previous)
}

func update(newImage: Data?, expected: String) throws {
    try require(geteuid() == 0, "root required")
    let disk = try LiveDisk.discover()
    try disk.allowWrite(rollback:newImage == nil)
    let root = try StoreIdentity.discover(disk)
    try checkSystem()
    try checkPower()
    let lock = try transactionLock()
    defer { close(lock) }
    let session = SessionFence(try bootSession())
    let rollback = newImage == nil
    try session.check(rollback:rollback)
    var assertion = IOPMAssertionID(0)
    try require(IOPMAssertionCreateWithName(kIOPMAssertionTypePreventUserIdleSystemSleep as CFString,
        IOPMAssertionLevel(kIOPMAssertionLevelOn),"Y700 ESP transaction" as CFString,&assertion) == kIOReturnSuccess,
        "cannot prevent idle sleep")
    defer { IOPMAssertionRelease(assertion) }

    let (plan,identity) = try disk.mounted(writable:false) { f -> (Transaction?,Data) in
        try f.checkLoader()
        let snapshot = try f.identity()
        let work = try makePlan(f,newImage:newImage,expected:expected,seed:disk.seed) { try freeBytes(f.folder) }
        try require(try f.identity() == snapshot, "identity changed during preflight")
        return (work,snapshot)
    }
    guard let tx = plan else {
        // A previous attempt may have switched the filename and then failed
        // fsck. Do not turn that error into success on immediate retry.
        try disk.checkFilesystem()
        try disk.mounted(writable:false) { f in
            try f.checkLoader()
            try verifiedReadback(f.prev,expected:expected)
            try verifiedReadback(f.boot,expected:expected)
            try require(try f.identity() == identity, "identity changed during recovery check")
        }
        print("PASS BOOT.BIN and PREV already match the requested SHA-256, fsck clean, no writes needed")
        return
    }
    try checkPower()
    try root.confirm(StoreIdentity.discover(disk))
    try confirmHealthy()
    try disk.mounted(writable:true) { f in
        try f.checkLoader()
        try require(try freeBytes(f.folder) >= tx.requiredFree, "ESP free space fell below staging budget")
        try tx.commit(f,beforePromotion:{ try session.mark(rollback:rollback) },
                      confirmAccess:{ try disk.checkAccess(at:f.root.path) },
                      confirmLease:{
            try session.confirmReservation()
            try require(try RootMedia.beneathRamBlock(root.media.bsd) == [root.media],
                        "root media changed before promotion")
            try require(try disk.lease() >= minimumWriteBudget, "lease lost before rename")
        }) {
            try disk.renew(at:f.root.path)
        }
    }
    try disk.mounted(writable:false) { f in
        try f.checkLoader()
        try tx.verify(f)
    }
    try session.confirmReservation()
    try root.confirm(StoreIdentity.discover(disk))
    print("PASS BOOT.BIN=\(tx.afterHash), PREV=\(tx.beforeHash ?? tx.afterHash), fsck and RO readback complete")
    print("Reboot separately to activate. A fallback boot does not rewrite BOOT.BIN.")
}
