// SPDX-License-Identifier: BSD-2-Clause-Patent
// Offline tests only. Never invoke device discovery, mounting or mailbox updates.
import Foundation
import zlib

var cases = 0
func ok(_ ok: Bool, _ msg: String) throws {
    guard ok else { throw Refusal("test failure: "+msg) }
    cases += 1
}
func refuses(_ name: String, _ f: () throws -> Void) throws {
    var failed = false
    do { try f() } catch { failed = true }
    try ok(failed,"accepted \(name)")
}
func testTransaction() throws {
    let fm = FileManager.default
    let root = fm.temporaryDirectory.appendingPathComponent("y700-ota-test-"+UUID().uuidString,isDirectory:true)
    try fm.createDirectory(at:root,withIntermediateDirectories:false)
    defer { try? fm.removeItem(at:root) }
    let f = BootFiles(root:root)
    try fm.createDirectory(at:f.folder,withIntermediateDirectories:true)
    let identity = exampleIdentity()
    try writeNew(f.id,identity)
    try ok(try f.identity() == identity,"DRID")
    var broken = identity
    broken[8] ^= 1
    try refuses("invalid DRID") { try validateIdentity(broken) }
    try refuses("blank DRID") { try validateIdentity(Data(repeating:0,count:64)) }
    let old = Data(repeating:0xa1,count:4096)
    let new = Data(repeating:0xb2,count:1024*1024+71)
    let older = Data(repeating:0xc3,count:2048)
    try writeNew(f.boot,old)
    try writeNew(f.prev,older)
    func make(_ a: Data?, _ b: Data, _ free: UInt64 = 1<<30) throws -> Transaction {
        try Transaction(before:a,target:b,identity:identity,expected:digest(b),free:free)
    }
    let backupMin = UInt64(old.count) + UInt64(new.count) + UInt64(32*1024*1024) - 1
    try refuses("backup space") { _ = try make(old,new,backupMin) }
    try refuses("same-image rotation") { _ = try make(old,old) }
    try refuses("mismatched trusted hash") {
        _ = try Transaction(before:old,target:new,identity:identity,expected:digest(older),free:1<<30)
    }
    try refuses("overwrite ID") { try writeNew(f.id,broken) }
    let tx = try make(old,new)
    for stop in 1...4 {
        var step = 0
        try refuses("interruption \(stop)") {
            try tx.commit(f) {
                step += 1
                if step == stop { throw Refusal("simulated lease loss") }
            }
        }
        try ok(step == stop,"unplanned error before lease loss")
        try ok(try regularBytes(f.boot) == old,"primary remained bootable")
        try ok(try regularBytes(f.prev) == (stop < 4 ? older : old),"backup boundary")
        try ok(!fm.fileExists(atPath:f.bootTemp.path) && !fm.fileExists(atPath:f.backupTemp.path),"staging cleanup")
    }
    // A changed or truncated staged image cannot be promoted by the final rename.
    var boundary = 0
    try refuses("staging corruption") {
        try tx.commit(f) {
            boundary += 1
            if boundary == 4 { try older.write(to:f.bootTemp) }
        }
    }
    try ok(boundary == 4 && (try regularBytes(f.boot)) == old,"corruption caught")
    try tx.commit(f) {}
    try tx.verify(f)
    try ok(try regularBytes(f.prev) == old && regularBytes(f.boot) == new,"apply")
    try refuses("stale primary") { try tx.commit(f) {} }
    try refuses("wrong rollback digest") { try make(nil,older).commit(f) {} }
    let rb = try make(nil,old)
    try rb.commit(f) {}
    try rb.verify(f)
    try ok(try regularBytes(f.prev) == old && regularBytes(f.boot) == old,"rollback")
    try ok(try f.identity() == identity,"identity preserved")
    try fm.createSymbolicLink(at:f.bootTemp,withDestinationURL:f.id)
    try refuses("linked file") { _ = try regularBytes(f.bootTemp) }
    try refuses("staged link") { try tx.commit(f) {} }
    try ok(try f.identity() == identity,"link target preserved")
    try fm.removeItem(at:f.bootTemp)
    try fm.removeItem(at:f.boot)
    try rb.commit(f) {}
    try ok(try regularBytes(f.boot) == old,"missing primary recovery")

    // Metadata and the input may change between the read-only and writable mount.
    let stale = try Transaction(before:nil,target:old,identity:identity,expected:digest(old),
                                free:1<<30,rollbackPrimary:.missing)
    try refuses("stale rollback plan") { try stale.commit(f) {} }
    var promotions = 0
    try rb.commit(f,beforePromotion:{ promotions += 1 }) {
        throw Refusal("unexpected staging on idempotent rollback")
    }
    try ok(promotions == 0, "same hash rollback needs no promotion")
    try Data().write(to:f.boot)
    try rb.commit(f) {}
    try ok(try regularBytes(f.boot) == old, "zero-length primary recovery")
    try older.write(to:f.prev)
    var step = 0
    try refuses("backup damaged during renewal") {
        try tx.commit(f,beforePromotion:{ promotions += 1 }) {
            step += 1
            if step == 3 { try older.write(to:f.backupTemp) }
        }
    }
    try ok(try step == 3 && promotions == 0 && regularBytes(f.boot) == old &&
           regularBytes(f.prev) == older, "invalid backup must not replace PREV")
    step = 0
    try refuses("PREV changed before primary switch") {
        try tx.commit(f) {
            step += 1
            if step == 4 { try older.write(to:f.prev) }
        }
    }
    try ok(try step == 4 && regularBytes(f.boot) == old, "primary switch requires verified backup")
    step = 0
    try refuses("primary changed during final renewal") {
        try tx.commit(f) {
            step += 1
            if step == 4 { try older.write(to:f.boot) }
        }
    }
    try ok(try step == 4 && regularBytes(f.boot) == older && regularBytes(f.prev) == old,
           "external primary change must not be lost")
    step = 0
    try refuses("PREV changed during rollback") {
        try rb.commit(f) {
            step += 1
            if step == 2 { try new.write(to:f.prev) }
        }
    }
    try ok(try step == 2 && regularBytes(f.boot) == older,"do not restore a changed PREV")
    try old.write(to:f.prev)
    let session = SessionFence(UUID(),parent:root.path)
    try session.check(rollback:false)
    try rb.commit(f,beforePromotion:{ try session.mark(rollback:true) }) {}
    try refuses("apply after rollback") { try session.check(rollback:false) }
    try session.check(rollback:true)
    try session.mark(rollback:true)
    let next = SessionFence(UUID(),parent:root.path)
    try next.check(rollback:false)
    try refuses("interruption before session reservation") {
        try tx.commit(f,beforePromotion:{ try next.mark(rollback:false) }) {
            throw Refusal("first write failed")
        }
    }
    try next.check(rollback:false)
    try tx.commit(f,beforePromotion:{ try next.mark(rollback:false) }) {}
    try refuses("duplicate apply") { try next.check(rollback:false) }
    try rb.commit(f,beforePromotion:{ try next.mark(rollback:true) }) {}
    try ok(try regularBytes(f.boot) == old && regularBytes(f.prev) == old, "rollback in same boot")
    let path = root.appendingPathComponent("lock").path
    let fd = try transactionLock(path)
    try refuses("concurrent status") { close(try transactionLock(path)) }
    close(fd)
    close(try transactionLock(path))

    let invalid = SessionFence(UUID(),parent:root.path)
    try fm.createDirectory(atPath:invalid.marker,withIntermediateDirectories:false)
    try refuses("rollback with malformed session marker") { try invalid.check(rollback:true) }
    try refuses("malformed session marker at switch") { try invalid.mark(rollback:true) }
    var reserved = 0
    try refuses("lease exhausted just before backup promotion") {
        try tx.commit(f,beforePromotion:{ reserved += 1 },confirmAccess:{ throw Refusal("expired") }) {}
    }
    try ok(try reserved == 0 && regularBytes(f.boot) == old, "interruption before preserving PREV")
    try older.write(to:f.boot)
    try refuses("lease exhausted just before rollback promotion") {
        try rb.commit(f,beforePromotion:{ reserved += 1 },confirmAccess:{ throw Refusal("expired") }) {}
    }
    try ok(try reserved == 0 && regularBytes(f.boot) == older && regularBytes(f.prev) == old,
           "no rollback promotion without lease")
    try rb.commit(f) {}
    try ok(try regularBytes(f.boot) == old, "rollback retry after expiry")

    let handle = try FileHandle(forWritingTo:f.boot)
    try handle.truncate(atOffset:UInt64(maxBoot+4096))
    try handle.close()
    try refuses("oversized target") { _ = try regularBytes(f.boot) }
    try rb.commit(f) {}
    try ok(try regularBytes(f.boot) == old && regularBytes(f.prev) == old, "oversized primary recovery")

    try older.write(to:f.prev)
    try refuses("backup replaced at commit boundary") {
        try tx.commit(f,beforePromotion:{ try new.write(to:f.prev) }) {}
    }
    try ok(try regularBytes(f.prev) == new && regularBytes(f.boot) == old, "preserve changed PREV")
    try old.write(to:f.prev)
    try older.write(to:f.boot)
    try refuses("staged rollback corrupted at session reservation") {
        try rb.commit(f,beforePromotion:{ try new.write(to:f.bootTemp) }) {}
    }
    try ok(try regularBytes(f.prev) == old && regularBytes(f.boot) == older, "no damaged rollback promotion")
}

func testCommitBoundaries() throws {
    let fm = FileManager.default
    let root = fm.temporaryDirectory.appendingPathComponent("y700-phase-"+UUID().uuidString,isDirectory:true)
    try fm.createDirectory(at:root,withIntermediateDirectories:false)
    defer { try? fm.removeItem(at:root) }
    let f = BootFiles(root:root)
    try fm.createDirectory(at:f.folder,withIntermediateDirectories:true)
    let identity = exampleIdentity()
    let old = Data(repeating:0x37,count:4096), new = Data(repeating:0x53,count:4096)
    let older = Data(repeating:0xaa,count:4096)
    try writeNew(f.id,identity)
    let tx = try Transaction(before:old,target:new,identity:identity,expected:digest(new),free:1<<30,previous:.missing)
    enum Interrupted: Error { case stop }
    for phase in Transaction.Phase.allCases {
        try old.write(to:f.boot)
        if fm.fileExists(atPath:f.prev.path) { try fm.removeItem(at:f.prev) }
        let session = SessionFence(UUID(),parent:root.path)
        do {
            try tx.commit(f,beforePromotion:{ try session.mark(rollback:false) },checkpoint:{
                if $0 == phase { throw Interrupted.stop }
            }) {}
            throw Refusal("unreached checkpoint")
        } catch Interrupted.stop {}
        let backup = phase == .backupReplaced || phase == .primaryReplaced
        try ok(try session.reserved() == backup, "session marker at \(phase)")
        try ok(try f.previousState() == (backup ? .present(digest(old)) : .missing), "PREV at \(phase)")
        try ok(try regularBytes(f.boot) == (phase == .primaryReplaced ? new : old), "primary at \(phase)")
        if backup {
            try refuses("stale transaction retry") { try tx.commit(f) {} }
            try refuses("duplicate promotion") { try session.check(rollback:false) }
        }
    }
    try old.write(to:f.boot)
    try older.write(to:f.prev)
    var writes = 0
    try refuses("PREV appeared after inspection") { try tx.commit(f) { writes += 1 } }
    try ok(try writes == 0 && regularBytes(f.prev) == older, "newly appeared PREV preserved")
    let plan = try Transaction(before:old,target:new,identity:identity,expected:digest(new),free:1<<30,
                               previous:f.previousState())
    try old.write(to:f.prev)
    try refuses("PREV changed at equal size") { try plan.commit(f) { writes += 1 } }
    try ok(try writes == 0 && regularBytes(f.prev) == old, "changed PREV preserved")
    try refuses("rotate away target backup") {
        _ = try Transaction(before:old,target:new,identity:identity,expected:digest(new),free:1<<30,
                            previous:.present(digest(new)))
    }
    let space = UInt64(new.count + 32*1024*1024)
    let reuse = try Transaction(before:old,target:new,identity:identity,expected:digest(new),free:space,
                                previous:f.previousState())
    try ok(!reuse.rotatePrevious && reuse.requiredFree == space, "reuse after interrupted rotation")
    try writeNew(f.backupTemp,older)
    var phases: [Transaction.Phase] = []
    let session = SessionFence(UUID(),parent:root.path)
    try reuse.commit(f,beforePromotion:{ try session.mark(rollback:false) },checkpoint:{ phases.append($0) }) {}
    try ok(try phases == [.staged,.primaryReplaced] && session.reserved(), "reuse performs one promotion")
    try ok(try regularBytes(f.backupTemp) == older && regularBytes(f.prev) == old, "leave unowned staging alone")
    try fm.removeItem(at:f.backupTemp)
    try old.write(to:f.boot)
    try older.write(to:f.prev)
    var checks = 0
    try refuses("PREV lost in final access check") {
        try plan.commit(f,confirmAccess:{
            checks += 1
            if checks == 2 { try older.write(to:f.prev) }
        }) {}
    }
    try ok(try checks == 2 && regularBytes(f.boot) == old, "pre-switch backup loss cannot promote target")
    checks = 0
    try refuses("lease lost during final revalidation") {
        try plan.commit(f,confirmLease:{
            checks += 1
            if checks == 2 { throw Interrupted.stop }
        }) {}
    }
    try ok(try checks == 2 && regularBytes(f.boot) == old && regularBytes(f.prev) == old, "old pair retained")
    try refuses("lost marker before promotion") {
        try reuse.commit(f,beforePromotion:{
            try fm.removeItem(atPath:session.marker)
        },confirmLease:{ try session.confirmReservation() }) {}
    }
    try ok(try regularBytes(f.boot) == old && regularBytes(f.prev) == old, "missing marker stops switch")
    try refuses("backup lost after switch") {
        try reuse.commit(f,checkpoint:{ if $0 == .primaryReplaced { try Data().write(to:f.prev) } }) {}
    }
    try ok(try regularBytes(f.boot) == new && f.previousState() == .empty, "verify detects late loss")
}

// Inject diskutil, mount, sync and sysctl effects without opening any device.
final class MockESP: EspVolume {
    var path: String?
    var writable = false
    var remaining: Int32 = 0
    var events: [String] = []
    var failure: String?
    func event(_ e: String) throws {
        events.append(e)
        if e == failure { throw Refusal("mock failure: "+e) }
    }
    func mountPath() throws -> String? { path }
    func inspectMount(_ point: String, writable: Bool) throws {
        try require(point == path && writable == self.writable,"wrong mock mount")
    }
    func mount(at point: String, writable: Bool) throws {
        try require(path == nil && (remaining > 0) == writable,"illegal mount state")
        path = point
        self.writable = writable
        try event(writable ? "rw" : "ro")
    }
    func unmount() throws {
        try event("unmount")
        if failure == "transient-unmount" {
            failure = nil
            throw Refusal("temporary busy mount")
        }
        if failure == "expired-on-unmount" { remaining = 0 }
        path = nil
    }
    func fsck() throws {
        try require(path == nil && remaining == 0, "unsafe fsck")
        try event("fsck")
        if failure == "lease-during-fsck" { remaining = 90 }
        if failure == "mount-during-fsck" { path = "/other" }
    }
    func lease() throws -> Int32 { remaining }
    var canRenew = true
    var expireAtRenew = false
    func request(_ action: LeaseAction) throws {
        switch action {
        case .acquire:
            if failure == "competing" {
                remaining = 90
                throw Refusal("another process acquired lease first")
            }
            try require(remaining == 0,"grant while leased")
            events.append("lease")
        case .renew:
            events.append("renew")
            if expireAtRenew { remaining = 0 }
            try require(canRenew && remaining > 0,"renewal rejected by kernel")
        case .revoke: events.append("revoke")
        }
        remaining = action.seconds
    }
    func acknowledge(_ action: LeaseAction) throws {
        if (failure == "lease" && action == .acquire) || (failure == "revoke" && action == .revoke) {
            throw Refusal("readback failure")
        }
    }
    func flushVolume() {
        events.append("sync")
        if failure == "expired-on-sync" { remaining = 0 }
    }
}

func testMounts() throws {
    let parent = FileManager.default.temporaryDirectory.path
    let disk = MockESP()
    try disk.mounted(writable:false,parent:parent) { _ in try disk.event("read") }
    try ok(disk.events == ["ro","read","unmount"],"read-only lifecycle")
    disk.events = []
    try disk.mounted(writable:true,parent:parent) { files in
        try disk.renew(at:files.root.path)
        try disk.event("commit")
        disk.remaining = 5
    }
    try ok(disk.events == ["fsck","lease","rw","renew","commit","renew","sync","unmount","revoke","fsck"],
           "write, flush lease and revoke order")
    try ok(disk.path == nil && disk.remaining == 0,"write cleanup")
    for failure in ["fsck","lease","rw","commit","unmount","revoke"] {
        let d = MockESP()
        d.failure = failure
        try refuses("mount operation "+failure) {
            try d.mounted(writable:true,parent:parent) { _ in try d.event("commit") }
        }
        try ok(d.remaining == 0 && (failure == "fsck" || d.events.contains("revoke")),
               "missing cleanup after "+failure)
        if failure == "unmount" { try ok(d.events.last == "revoke","no fsck of mounted filesystem") }
    }
    try ok(LeaseAction.acquire.key == leaseKey && LeaseAction.renew.key == renewKey
           && LeaseAction.revoke.key == leaseKey && LeaseAction.acquire.seconds == 180, "lease ABI")
    let racing = MockESP()
    racing.expireAtRenew = true
    try refuses("lease expired between observation and renewal") {
        try racing.mounted(writable:true,parent:parent) { f in try racing.renew(at:f.root.path) }
    }
    try ok(racing.events == ["fsck","lease","rw","renew","sync","unmount","revoke"],
           "expired lease was never re-opened")
    let competitor = MockESP()
    competitor.failure = "competing"
    try refuses("concurrent external grant") {
        try competitor.mounted(writable:true,parent:parent) { _ in }
    }
    try ok(competitor.remaining == 90 && !competitor.events.contains("revoke"),"preserve foreign lease")
    let prior = MockESP()
    prior.canRenew = false
    try prior.mounted(writable:true,parent:parent) { f in
        try ok(prior.remaining == 180, "PK02 initial grant")
        prior.remaining = 30
        try prior.renew(at:f.root.path)
        try ok(prior.remaining == 30, "PK02 boundary")
    }
    try ok(prior.events == ["fsck","lease","rw","sync","unmount","revoke","fsck"], "single grant only")
    for left: Int32 in [0,1,29] {
        let old = MockESP()
        old.canRenew = false
        try refuses("PK02 lease too short") {
            try old.mounted(writable:true,parent:parent) { f in
                old.remaining = left
                try old.renew(at:f.root.path)
            }
        }
        try ok(old.events.filter { $0 == "lease" }.count == 1 && !old.events.contains("renew")
               && old.remaining == 0, "no legacy rearm")
    }
    let expired = MockESP()
    try refuses("lease revoked by sleep") {
        try expired.mounted(writable:true,parent:parent) { f in
            expired.remaining = 0
            try expired.renew(at:f.root.path)
        }
    }
    try ok(expired.events.filter { $0 == "lease" }.count == 1 && expired.path == nil &&
           expired.events.last == "revoke", "never regrant a revoked lease")
    let vanished = MockESP()
    try refuses("unexpected unmount") {
        try vanished.mounted(writable:true,parent:parent) { _ in vanished.path = nil }
    }
    try ok(vanished.remaining == 0, "lost mount revocation")
    let busy = MockESP()
    busy.remaining = 10
    try refuses("foreign lease") { try busy.mounted(writable:true,parent:parent) { _ in } }
    try ok(busy.remaining == 10 && busy.events.isEmpty, "foreign lease unchanged")
    let borrowed = MockESP()
    borrowed.path = "/already-mounted"
    try borrowed.mounted(writable:false,parent:parent) { _ in try borrowed.event("read") }
    try ok(borrowed.events == ["read"], "preserve pre-existing read-only mount")
    for failure in ["expired-on-sync","expired-on-unmount"] {
        let d = MockESP()
        d.failure = failure
        try refuses("successful OTA after "+failure) {
            try d.mounted(writable:true,parent:parent) { _ in try d.event("commit") }
        }
        try ok(d.remaining == 0 && d.path == nil && d.events.last == "revoke",
               "unmount and revoke after "+failure)
    }
    for preexisting in [true,false] {
        let d = MockESP()
        if preexisting { d.path = "/already-mounted" }
        try refuses("external lease acquired during readback") {
            try d.mounted(writable:false,parent:parent) { _ in d.remaining = 90 }
        }
        try ok(d.remaining == 90 && !d.events.contains("revoke"), "leave external lease alone")
    }
    try refuses("borrowed mount disappeared") {
        try borrowed.mounted(writable:false,parent:parent) { _ in borrowed.path = nil }
    }
    for preexisting in [true,false] {
        let d = MockESP()
        if preexisting { d.path = "/already-mounted" }
        try refuses("mount mode changed during readback") {
            try d.mounted(writable:false,parent:parent) { _ in d.writable = true }
        }
        try ok(!d.events.contains("unmount") && !d.events.contains("revoke"), "leave altered mounts alone")
    }
    for failure in ["lease-during-fsck","mount-during-fsck"] {
        let d = MockESP()
        d.failure = failure
        try refuses("false clean check with "+failure) { try d.checkFilesystem() }
        try ok(d.events == ["fsck"], "no further activity after interrupted fsck")
    }
    for writable in [true,false] {
        let d = MockESP()
        d.failure = "transient-unmount"
        try refuses("first unmount failure concealed") {
            try d.mounted(writable:writable,parent:parent) { _ in }
        }
        try ok(d.events.filter { $0 == "unmount" }.count == 2 && d.path == nil && d.remaining == 0,
               "bounded cleanup after temporary unmount failure")
        try d.mounted(writable:false,parent:parent) { _ in try d.event("retry") }
        try ok(d.events.suffix(3) == ["ro","retry","unmount"],"later read-only retry")
    }
}

let offlineVersions = ["0.17.0", "0.17.1"]
let releases = ["0.14.9", "0.15.0"] + offlineVersions

func testKernelVersions() throws {
    for version in releases {
        let kc = try kernelFixture(version)
        try checkKernel(kc,ota:false,version:version)
        let powerKit = try kernelFixture(version,ota:true)
        try checkKernel(powerKit,ota:true,version:version)
        try checkKernel(powerKit,ota:false,version:version)
        if offlineVersions.contains(version) {
            let missing = try kernelFixture(version) { $0[0].removeValue(forKey:"OSBundleLibraries") }
            try refuses("incomplete current dependencies") { try checkKernel(missing,ota:false,version:version) }
            let noTouch = try kernelFixture(version,ota:true) {
                var libs = $0[10]["OSBundleLibraries"] as! [String:String]
                libs.removeValue(forKey:"org.erhai.driver.ARMPlatformStandIn")
                libs["org.erhai.driver.NativeUfs"] = version
                $0[10]["OSBundleLibraries"] = libs
            }
            try refuses("missing Touch DMA dependency") { try checkKernel(noTouch,ota:true,version:version) }
        }
        let dup = try kernelFixture(version,duplicate:true)
        try refuses("duplicate KC inventory") { try checkKernel(dup,ota:false,version:version) }
        for other in releases where other != version {
            try refuses("KC \(version) vs ADT \(other)") { try checkKernel(kc,ota:false,version:other) }
            try refuses("OTA KC \(version) vs ADT \(other)") { try checkKernel(powerKit,ota:true,version:other) }
            for key in ["CFBundleVersion","CFBundleShortVersionString","OSBundleCompatibleVersion"] {
                let mixed = try kernelFixture(version) { $0[29][key] = other }
                try refuses("mixed \(key)") { try checkKernel(mixed,ota:false,version:version) }
            }
            let mixed = try kernelFixture(version) {
                var libs = $0[0]["OSBundleLibraries"] as! [String:String]
                libs["org.erhai.driver.NativeRamBlock"] = other
                $0[0]["OSBundleLibraries"] = libs
            }
            try refuses("mixed local dependency") { try checkKernel(mixed,ota:false,version:version) }
        }
    }
    print("PASS KC/ADT 4 matching pairs, 12 mixed pairs refused, including per-driver version checks")
}

// Build / -> APFS container -> physical partition -> whole NativeRamBlock
// without consulting IOKit, diskutil, a live filesystem or any device.
func testStoreIdentity() throws {
    let mib = StoreIdentity.mib
    let uuid = UUID()
    let root: StoreFields = ["ParentWholeDisk":"disk3","VolumeUUID":uuid.uuidString]
    let apfs: StoreFields = ["ContainerReference":"disk3","DesignatedPhysicalStore":"disk9s2",
                             "PhysicalStores":[["DeviceIdentifier":"disk9s2"]]]
    let store: StoreFields = ["DeviceIdentifier":"disk9s2","ParentWholeDisk":"disk9"]
    let small: UInt64 = 208_718_004_224, large: UInt64 = 464_630_317_056
    let disk = RootMedia(bsd:"disk9",bytes:large,entry:74)
    func resolve(_ seed: UInt64, _ entries: [RootMedia], _ containers: [StoreFields],
                 _ volume: StoreFields, _ part: StoreFields) throws -> StoreIdentity {
        try StoreIdentity.resolve(seed:seed,read:{ command in
            if command == ["info","-plist","/"] { return volume }
            if command == ["apfs","list","-plist"] { return ["Containers":containers] }
            if command == ["info","-plist","disk9s2"] { return part }
            throw Refusal("unexpected diskutil command")
        },probe:{ bsd in
            try ok(bsd == "disk9","query the root's whole medium only")
            return entries
        })
    }
    let live = try resolve(large,[disk],[["ContainerReference":"disk5"],apfs],root,store)
    try ok(live.media == disk && live.system == uuid && live.seedPrefix == "17db8e10","live volume and seed")
    let other = try resolve(small,[RootMedia(bsd:"disk9",bytes:small,entry:70)],[apfs],root,store)
    try ok(other.seedPrefix == "6ce70411","other supported store")
    for entries in [[],[disk,disk],[other.media],[RootMedia(bsd:"disk7",bytes:large,entry:74)],
                    [RootMedia(bsd:"disk9",bytes:large,entry:0)]] {
        try refuses("foreign, missing or ambiguous root media") { _ = try resolve(large,entries,[apfs],root,store) }
    }
    var multiple = apfs
    multiple["PhysicalStores"] = [["DeviceIdentifier":"disk9s2"],["DeviceIdentifier":"disk6s2"]]
    var foreign = apfs
    foreign["DesignatedPhysicalStore"] = "disk6s2"
    for containers in [[],[apfs,apfs],[multiple],[foreign]] {
        try refuses("ambiguous store") { _ = try resolve(large,[disk],containers,root,store) }
    }
    try refuses("unknown system volume") { _ = try resolve(large,[disk],[apfs],[:],store) }
    try refuses("wrong physical parent") { _ = try resolve(large,[disk],[apfs],root,[:]) }
    try live.confirm(live)
    try refuses("reused BSD name") {
        try live.confirm(StoreIdentity(system:uuid,media:RootMedia(bsd:"disk9",bytes:large,entry:75)))
    }
    try refuses("different root") { try live.confirm(StoreIdentity(system:UUID(),media:disk)) }
    try refuses("different geometry") { try live.confirm(other) }
    let original = small/mib
    let system: StoreFields = ["uuid":uuid.uuidString.lowercased(),"role":1,"name":"System"]
    let data: StoreFields = ["uuid":UUID().uuidString,"role":64,"name":"Data"]
    func scan(_ volumes: [StoreFields], _ size: Any, _ explicit: Any? = nil) throws -> Data {
        var spec: StoreFields = ["isc":["offset":mib,"size":1024*mib],
                                 "main":["offset":1025*mib,"size":size,"volumes":volumes] as StoreFields]
        if let value = explicit { spec["size_mib"] = value }
        return try JSONSerialization.data(withJSONObject:spec)
    }
    let active = (original-1026)*mib
    for source in [try scan([system,data],active),try scan([system,data],active,original)] {
        try ok(try other.scan(source,adjust:false) == source,"matching layout changed")
        try refuses("wrong builder capacity") { _ = try live.scan(source,adjust:false) }
        let copy = try live.scan(source,adjust:true)
        try ok(try live.scan(copy,adjust:false) == copy,"adjusted scan rejected")
        try ok(try live.scan(copy,adjust:true) == copy,"scan change not idempotent")
        let object = try JSONSerialization.jsonObject(with:copy) as! StoreFields
        let main = object["main"] as! StoreFields
        try ok((main["size"] as? NSNumber)?.uint64Value == large-1026*mib &&
               (object["size_mib"] as? NSNumber)?.uint64Value == large/mib,
               "FC trailing GPT MiB was lost")
        try ok((main["volumes"] as? NSArray) == [system,data] as NSArray, "changed volume metadata")
    }
    for invalid in [try scan([data],active),try scan([system,system],active),
                    try scan([["uuid":UUID().uuidString,"role":1]],active),
                    try scan([system],active+1),try scan([system],true),
                    try scan([system],active,original+1),try scan([system],active,0),
                    try scan([system],active,"199049"),Data("{}".utf8)] {
        try refuses("invalid scan calibration") { _ = try live.scan(invalid,adjust:true) }
    }
    print("PASS live root, IOMedia identity, both SHNGSEED2 values and independent FC scan copies")
}

func testPolicy() throws {
    func disk(_ boot: UInt64 = 1, _ mac: UInt64 = 1, _ valid: UInt64 = 1, _ seed: UInt64 = 464_630_317_056,
              _ blocks: UInt64 = 113_438_715, _ name: String = "disk12") -> LiveDisk {
        LiveDisk(bsd:name,espFirst:10168320,espBlocks:262144,nvramFirst:10430464,nvramBlocks:2048,
                 macosFirst:10432512,macosBlocks:blocks,seed:seed,bootAttempts:boot,
                 macosAttempts:mac,guardValid:valid,canRenew:true)
    }
    var n = 0
    try disk().awaitMediaMode(writable:true,probe:{ (disk(),n >= 3) },pause:{n += 1})
    try ok(n == 3, "wait for IOMedia")
    try refuses("incomplete write protection") {
        try disk().awaitMediaMode(writable:false,probe:{ (disk(),true) },pause:{})
    }
    try refuses("media changed during lease") {
        try disk().awaitMediaMode(writable:true,probe:{ (disk(2),true) },pause:{})
    }
    try disk().allowWrite(rollback:false)
    try disk(2,3).allowWrite(rollback:true)
    try disk(2,1).allowWrite(rollback:true)
    try refuses("impossible boot counter") { try disk(3,3).allowWrite(rollback:true) }
    try refuses("inconsistent macos count") { try disk(1,2).allowWrite(rollback:true) }
    try disk(1,1,1,208_718_004_224).allowWrite(rollback:false)
    try refuses("unconfirmed boot") { try disk(2,2).allowWrite(rollback:false) }
    try refuses("possible fallback") { try disk(2,3).allowWrite(rollback:false) }
    try refuses("unknown attempt count") { try disk(0,0).allowWrite(rollback:true) }
    try refuses("no guard") { try disk(1,1,0).allowWrite(rollback:true) }
    try refuses("unknown seed") { try disk(1,1,1,8192).checkGeometry() }
    try refuses("undersized store") { try disk(1,1,1,464_630_317_056,1000).checkGeometry() }
    try refuses("partition node") { try disk(1,1,1,464_630_317_056,113_438_715,"disk12s1").checkGeometry() }
    try ok(powerSafe("AC Power 49%"),"AC")
    try ok(!powerSafe("Battery Power 49%") && powerSafe("Battery Power 50%"),"50% boundary")
    try ok(!powerSafe("AC Power") && !powerSafe("Battery Power 101%") && !powerSafe("99%"),"unknown power")
    try refuses("bad digest") { _ = try checkedDigest(String(repeating:"G",count:64)) }
    for version in ["0.14.9", "0.15.0"] {
        for rev in ["local-source", "abcdef012345"] {
            let fw = firmwarePrefix + version + " (" + rev + ")"
            try ok(validFirmware(fw) && firmwareVersion(fw) == version, "paired firmware identity")
        }
    }
    for version in offlineVersions {
        for rev in ["local-source", "abcdef012345"] {
            let fw = firmwarePrefix + version + " (" + rev + ")"
            try ok(firmwareVersion(fw) == version, "read-only firmware recognition")
            try ok(!validFirmware(fw), "read-only recognition changed live firmware policy")
        }
    }
    for bad in ["0.17.0 (abcdef01234)", "0.17.0 (ABCDEF012345)", "0.17.0 (local-source)junk",
                "0.17.1 (abcdef01234)", "0.17.1 (ABCDEF012345)", "0.17.1 (local-source)junk",
                "0.16.0 (abcdef012345)", "0.17.2 (abcdef012345)", "0.15.1 (abcdef012345)",
                "0.14.8 (abcdef012345)", "0.15.0 (1234)",
                "0.15.0 (ABCDEF012345)", "0.15.0 (local-source)junk"] {
        try ok(!validFirmware(firmwarePrefix + bad) && firmwareVersion(firmwarePrefix + bad) == nil,
               "invalid firmware identity")
    }
    try refuses("empty image") { try checkBundle(Data(),ota:true) }
    try refuses("empty offline image") { _ = try inspectBundle(Data(),ota:false,readOnly:true) }
    try refuses("truncated bundle header") { _ = try Data([0,1]).u32(0) }
    try refuses("invalid packed disk") { _ = try checkRamdisk(Data(repeating:0,count:64)) }
    try refuses("bogus trust module") { try checkTrust(Data(repeating:255,count:512)) }
}

// Exercise the same read-only planning and diagnostic paths as live recovery.
// The fixture is a real release image, the directory and identity are disposable.
func testRecovery(_ image: Data, seed: UInt64) throws {
    let fm = FileManager.default
    let root = fm.temporaryDirectory.appendingPathComponent("y700-recovery-"+UUID().uuidString,isDirectory:true)
    try fm.createDirectory(at:root,withIntermediateDirectories:false)
    defer { try? fm.removeItem(at:root) }
    let f = BootFiles(root:root)
    try fm.createDirectory(at:f.folder,withIntermediateDirectories:true)
    try writeNew(f.id,exampleIdentity())
    try writeNew(f.prev,image)
    let expected = digest(image)
    func restore() throws -> Transaction? {
        try makePlan(f,newImage:nil,expected:expected,seed:seed) { 1<<30 }
    }
    var reports: [String] = []
    func inspect() throws {
        reports.removeAll()
        try describeImages(f,seed:seed) { reports.append($0) }
    }
    try refuses("missing primary status") { try inspect() }
    try ok(reports.count == 2 && reports[0].contains("absent") && reports[1].contains(expected),
           "missing primary must not hide backup")
    guard let missing = try restore() else { throw Refusal("no plan for missing primary") }
    try Data().write(to:f.boot)
    try refuses("changed primary after preflight") { try missing.commit(f) {} }
    try refuses("empty primary status") { try inspect() }
    try ok(reports.count == 2 && reports[0].contains("invalid") && reports[1].contains(expected),
           "invalid primary must not hide backup")
    guard let restoreEmpty = try restore() else { throw Refusal("no plan for empty primary") }
    try restoreEmpty.commit(f) {}
    try inspect()
    try ok(reports.count == 3 && reports[2].contains("identical"), "same image is not a distinct fallback")
    try writeNew(f.bootTemp,Data(image.prefix(512)))
    try writeNew(f.backupTemp,Data(image.prefix(256)))
    try writeNew(f.folder.appendingPathComponent("YT8000XY.TMP"),Data([1]))
    try inspect()
    try ok(reports.count == 4 && reports[3].contains("2 possible leftover"), "report exact staging pattern")
    let repeated = try makePlan(f,newImage:nil,expected:expected,seed:seed) { throw Refusal("no space") }
    try ok(repeated == nil, "already restored does not need space")
    try ok(try regularBytes(f.bootTemp) == image.prefix(512) && regularBytes(f.backupTemp) == image.prefix(256),
           "read-only recovery leaves leftovers alone")
    try fm.removeItem(at:f.bootTemp)
    try fm.removeItem(at:f.backupTemp)
    try refuses("wrong expected digest for repeated rollback") {
        _ = try makePlan(f,newImage:nil,expected:String(repeating:"0",count:64),seed:seed) { 1<<30 }
    }
    let partial = Data(image.prefix(512))
    try partial.write(to:f.prev)
    try refuses("short backup") { _ = try restore() }
    try refuses("truncated backup with matching SHA") {
        _ = try makePlan(f,newImage:nil,expected:digest(partial),seed:seed) { 1<<30 }
    }
    try refuses("truncated backup status") { try inspect() }
    try ok(reports.count == 2 && reports[0].contains(expected) && reports[1].contains("invalid"),
           "invalid backup is not a candidate")
    try fm.removeItem(at:f.prev)
    try refuses("missing backup") { _ = try restore() }
    try inspect()
    try ok(reports.count == 2 && reports[1].contains("absent"),"first install status")
    try refuses("missing PREV after a promotion was reserved") {
        try describeImages(f,seed:seed,reserved:true) { _ in }
    }
    try fm.createDirectory(at:f.prev,withIntermediateDirectories:false)
    do {
        _ = try makePlan(f,newImage:image,expected:expected,seed:seed) { 1<<30 }
        throw Refusal("accepted directory as backup destination")
    } catch let error as Refusal {
        try ok(error.description == "invalid PREV file type","backup destination checked during preflight")
    }
    try verifiedReadback(f.boot,expected:expected)
    print("PASS real recovery fixture",expected)
}

var recoveryTested = Set<String>()
func testImage(_ file: String) throws {
    let data = try regularBytes(URL(fileURLWithPath:file))
    let (seed,version) = try inspectBundle(data,ota:false,readOnly:true)
    let sizes = try (0..<4).map { try data.u32(4*$0) }
    let tree = try data.field(1040+sizes[0],sizes[1])
    let firmware = try tree.property("system-firmware-version")
    try ok(firmwareVersion(firmware) == version, "offline ADT identity")
    let kc = try data.field(1040,sizes[0])
    try checkKernel(kc,ota:false,version:version)
    for other in releases where other != version {
        try refuses("mixed ADT and driver versions") { try checkKernel(kc,ota:false,version:other) }
    }
    if offlineVersions.contains(version) {
        try refuses("offline-only image on live path") { try checkBundle(data,ota:false) }
    } else {
        try ok(try checkBundle(data,ota:false) == seed, "historical base compatibility")
    }
    let cmd = try data.field(16,1024).cstring()+" "+tree.property("erhai-boot-args")
    let rd = try data.field(1040+sizes[0]+sizes[1],sizes[2])
    try refuses("cross-capacity image") { _ = try checkRamdisk(rd,liveSize:seed == 208_718_004_224 ? 464_630_317_056 : 208_718_004_224) }
    try refuses("duplicate option") { try checkArguments(cmd+" erhai-boot-guard=360",ota:false) }
    try refuses("short watchdog") { try checkArguments(cmd.replacingOccurrences(of:"guard=360",with:"guard=15"),ota:false) }
    let clean = cmd.split(separator:" ").filter { !$0.hasPrefix("native-gop-display-shot=") }.joined(separator:" ")
    try checkArguments(clean,ota:false)
    try checkArguments(clean+" native-gop-display-shot=1",ota:false)
    for value in ["0","2","1 native-gop-display-shot=1"] {
        try refuses("invalid panel readout switch") { try checkArguments(clean+" native-gop-display-shot="+value,ota:false) }
    }
    try refuses("unknown flag") { try checkArguments(cmd+" unknown=1",ota:false) }
    try refuses("wrong port policy") { try checkArguments(cmd.replacingOccurrences(of:"yhh=6",with:"yhh=0"),ota:false) }
    try refuses("missing host ID") { try checkArguments(cmd.replacingOccurrences(of:"yha=1",with:""),ota:false) }
    if cmd.contains("elden-charge-ctrl=") {
        let ota = try inspectBundle(data,ota:true,liveSize:seed,readOnly:true)
        try ok(ota.seed == seed && ota.version == version, "offline OTA identity")
        if offlineVersions.contains(version) {
            try refuses("offline-only recovery target") { try checkBundle(data,ota:true,liveSize:seed) }
        } else {
            try checkBundle(data,ota:true,liveSize:seed)
            if recoveryTested.insert(version).inserted { try testRecovery(data,seed:seed) }
        }
    } else {
        try refuses("legacy image as OTA") { try checkBundle(data,ota:true) }
        try refuses("base image as offline OTA") { _ = try inspectBundle(data,ota:true,readOnly:true) }
        let safe = cmd+" sm8750-dpu-cold=0 sm8750-sleep-wake=1 elden-charge-ctrl=0 elden-touch-dma=0"
            + " sm8750-sleep-cancel=1 native-ufs-suspend-cancel=1 sm8750-sleep-poll=250"
        for change in ["sm8750-sleep-cancel=1", "native-ufs-suspend-cancel=1", "sm8750-sleep-poll=250"] {
            try refuses("missing "+change) { try checkArguments(safe.replacingOccurrences(of:change,with:""),ota:true) }
        }
        try checkArguments(safe,ota:true)
        let bad = safe.replacingOccurrences(of:"state=2",with:"state=3")
        try refuses("state 3 without cold path") { try checkArguments(bad,ota:true) }
        let panel = safe.replacingOccurrences(of:"cold=0",with:"cold=3")
            .replacingOccurrences(of:"dma=0",with:"dma=1")
        let charge = safe.replacingOccurrences(of:"ctrl=0",with:"ctrl=1")
        let deep = panel.replacingOccurrences(of:"state=2",with:"state=3")
            .replacingOccurrences(of:"ctrl=0",with:"ctrl=1")+" sm8750-gpu-suspend-rails=0"
        try checkArguments(charge,ota:true)
        try checkArguments(panel,ota:true)
        try checkArguments(deep,ota:true)
        try refuses("unrecognized profile") {
            try checkArguments(charge.replacingOccurrences(of:"dma=0",with:"dma=1"),ota:true)
        }
    }
    print("PASS offline image",digest(data),"KC/ADT",version,"seed",seed)
}

do {
    try testTransaction()
    try testCommitBoundaries()
    try testKernelVersions()
    try testPolicy()
    try testStoreIdentity()
    try testMounts()
    for file in CommandLine.arguments.dropFirst() { try testImage(file) }
    print("PASS \(cases) offline OTA checks")
} catch { fputs("FAIL: \(error)\n",stderr); exit(1) }
