// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026 chenyuhao0628 and contributors.
// Portions derived from onepluspad-2pro-macos, copyright (c) 2026 yzddMr6 and contributors.
// Adapted from tools/EldenOta/elden-ota.swift (63bb0b66), for the local TM02 board contract.
// See ../LICENSES/legion-y700-gen4-macos.txt.
import Foundation
import CryptoKit
import Darwin

struct Refusal: Error, CustomStringConvertible {
    let description: String
    init(_ reason: String) { description = reason }
}

func require(_ ok: Bool, _ reason: String) throws {
    if !ok { throw Refusal(reason) }
}

func hex<D: Sequence>(_ bytes: D) -> String where D.Element == UInt8 {
    bytes.map { String(format: "%02x", $0) }.joined()
}
func digest(_ data: Data) -> String { hex(SHA256.hash(data: data)) }
func checkedDigest(_ s: String) throws -> String {
    try require(s.utf8.count == 64 && s.utf8.allSatisfy {
        (48...57).contains($0) || (97...102).contains($0) || (65...70).contains($0)
    }, "expected a 64-digit SHA-256 from a trusted build")
    return s.lowercased()
}

extension Data {
    // All offsets are relative to the slice, including nonzero-based Data slices.
    func uint<T: FixedWidthInteger>(_ offset: Int, _ type: T.Type) throws -> T {
        try require(offset >= 0 && offset <= count - MemoryLayout<T>.size, "truncated integer")
        return T(littleEndian: withUnsafeBytes { $0.loadUnaligned(fromByteOffset: offset, as: T.self) })
    }
    func u32(_ offset: Int) throws -> Int { Int(try uint(offset, UInt32.self)) }
    func u64(_ offset: Int) throws -> UInt64 { try uint(offset, UInt64.self) }
    func field(_ pos: Int, _ length: Int) throws -> Data {
        try require(pos >= 0 && length >= 0 && pos <= count-length, "field outside image")
        return self[(startIndex+pos)..<(startIndex+pos+length)]
    }
    func has(_ string: String) -> Bool { range(of: Data(string.utf8)) != nil }
    func cstring() throws -> String {
        guard let end = firstIndex(of: 0), end > startIndex, self[end...].allSatisfy({ $0 == 0 }),
              let value = String(data: self[..<end], encoding: .ascii),
              value.utf8.allSatisfy({ (32...126).contains($0) }) else {
            throw Refusal("invalid or unterminated boot string")
        }
        return value
    }
    func property(_ name: String) throws -> String {
        let key = Data(name.utf8) + Data(repeating: 0, count: 32-name.utf8.count)
        guard let r = range(of: key), range(of: key, in: r.upperBound..<endIndex) == nil else {
            throw Refusal("missing or duplicate ADT property \(name)")
        }
        let p = r.upperBound-startIndex
        let n = try u32(p)
        try require(n > 0 && n <= 4096, "oversized ADT property")
        return try field(p+4, n).cstring()
    }
}

let diskSizes: Set<UInt64> = [208_718_004_224, 464_630_317_056]
let profile = "TB322FC-TM02-v1"
let minBoot = 80*1024*1024
let maxBoot = 300*1024*1024
let firmwarePrefix = "Y700-macOS TB322FC I v"

// Keep the same dependency checks for both offline-only releases. Live
// preflight and recovery continue to share the original allowlist.
private let inspectionOnly = ["0.17.1", "0.17.0"]
private let liveVersions = ["0.15.0", "0.14.9"]

func firmwareVersion(_ value: String, readOnly: Bool = true) -> String? {
    for version in (readOnly ? inspectionOnly + liveVersions : liveVersions) {
        let prefix = firmwarePrefix + version + " ("
        guard value.hasPrefix(prefix), value.hasSuffix(")") else { continue }
        let revision = value.dropFirst(prefix.count).dropLast()
        if revision == "local-source" || (revision.utf8.count == 12 &&
            revision.utf8.allSatisfy({ (48...57).contains($0) || (97...102).contains($0) })) {
            return version
        }
    }
    return nil
}

func validFirmware(_ value: String) -> Bool { firmwareVersion(value,readOnly:false) != nil }

// No inheritance of arbitrary boot switches from another board. The TM02 aliases
// yuh/yhh/yha and native PTN3222 support are intentionally different from Elden's.
func checkArguments(_ command: String, ota: Bool) throws {
    let stable = """
    sheng-smp=1 native-ufs-root=1 offline-apfs-load=1 rootauth=0 sm8750-wifi-iova=1 sm8750-wifi-phy=3
    sm8750-wifi-sheng=0x7b sm8750-wifi-country=CN data-persist=2 sm8750-bt=1 bt_pcie_srs=2
    bt-transport-override=3 sm8750-usb-shell=0 sm8750-rotate=3 ywl=0 ywa=1 ywn=1 pstore-console=0xafffa0000
    pstore-console-size=0x40000 vm_compressor=4 sm8750-usb=2 yut=0 sm8750-usb-net=1 ynt=1
    droidvm-timebase-hz=24000000 sm8750-gpu=2 panic_on_crash_disabled=1 acm_fastsim=1 sm8750-wifi=8
    stdio-log=apfs_boot_util sm8750-gpu-mem-ws-reserve-mib=1536 yg=1 sm8750-dpu=2 yf=4 yl=1 ys=1
    erhai-buttons=1 sm8750-cpuidle=2 sm8750-rtc=1 sm8750-rtc-sdam-offset=0xbc
    erhai-reset-cause-sdam=0x6e erhai-panic-record=0xafff20100 sm8750-policy=2 y7bl=2 sm8750-video=6
    yvv=1 erhai-port-events=1 yuh=1 sm8750-usbhost=4 yhh=6 yha=1 sm8750-usb-hid=1 erhai-boot-guard=360
    erhai-boot-guard-exec=WindowServer erhai-reset-to=normal project-image=1 sm8750-sleep=1
    sm8750-llcc-island=0 sm8750-llcc-island-live=1 sm8750-sleep-hall-gpio=0 sm8750-gpu-suspend=1
    native-ufs-suspend=1 sm8750-torch=2 sm8750-sensors=4 keepsyms=1
    """
    var required = Set(stable.split(whereSeparator: { $0.isWhitespace }).map(String.init))
    var values: [String:String] = [:]
    let extras = ["native-gop-display-shot":["1"], "sm8750-sleep-state":["2","3"], "sm8750-dpu-cold":["0","3"],
                  "sm8750-sleep-wake":["1"], "sm8750-gpu-suspend-rails":["0"],
                  "sm8750-sleep-cancel":["1"], "native-ufs-suspend-cancel":["1"],
                  "sm8750-sleep-poll":["250"], "elden-touch-dma":["0","1"], "elden-charge-ctrl":["0","1"]]
    for token in command.split(separator: " ") {
        let parts = token.split(separator: "=", omittingEmptySubsequences: false)
        try require(parts.count == 2, "malformed boot argument")
        let key = String(parts[0]), val = String(parts[1])
        try require(values.updateValue(val, forKey: key) == nil, "duplicate \(key)")
        try require(required.remove(String(token)) != nil || extras[key]?.contains(val) == true,
                    "unsupported value or switch: \(key)")
    }
    try require(required.isEmpty, "missing TM02 switches: \(required.sorted().joined(separator: " "))")
    try require(values["sm8750-sleep-state"] != nil, "missing sleep state")
    if ota {
        for key in ["sm8750-dpu-cold", "sm8750-sleep-wake", "elden-touch-dma", "elden-charge-ctrl",
                    "sm8750-sleep-cancel", "native-ufs-suspend-cancel", "sm8750-sleep-poll"] {
            try require(values[key] != nil, "missing OTA profile setting \(key)")
        }
    }
    let deep = values["sm8750-sleep-state"] == "3"
    if ota {
        // Match the four audited profiles in y700_powerkit/integration.py.
        let panel = values["sm8750-dpu-cold"] == "3"
        let charge = values["elden-charge-ctrl"] == "1"
        try require((values["elden-touch-dma"] == "1") == panel &&
                    (values["sm8750-gpu-suspend-rails"] == "0") == deep &&
                    deep == (panel && charge), "unknown sleep/charge/DP profile")
    }
    if deep {
        try require(values["sm8750-dpu-cold"] == "3" && values["sm8750-sleep-wake"] == "1"
                    && values["sm8750-gpu-suspend-rails"] == "0", "unsafe state 3 profile")
    }
}

func checkRamdisk(_ rd: Data, liveSize: UInt64? = nil) throws -> UInt64 {
    // Two DBRDISK1 records. The first must be exactly the empty system seed.
    for off in [0, 32] {
        try require(try rd.field(off,8) == Data("DBRDISK1".utf8) && rd.u32(off+8) == 1
                    && rd.u32(off+12) == 4096, "wrong packed disk format")
    }
    let seed = try rd.u64(16)
    try require(try diskSizes.contains(seed) && (liveSize ?? seed) == seed && rd.u64(24) == 0, "wrong Data seed or extent count")
    let logical = try rd.u64(48), count = try rd.u64(56)
    try require(logical == 106_954_752 && count > 0 && count <= 65536, "bad Project geometry")
    var cursor = 64 + Int(count)*16
    var end: UInt64 = 0
    for i in 0..<Int(count) {
        let pos = try rd.u64(64+i*16), size = try rd.u64(72+i*16)
        try require(pos >= end && pos < logical && size > 0 && size <= logical-pos
                    && pos%4096 == 0 && size%4096 == 0 && (i != 0 || pos == 0), "bad Project extent")
        if i == 0 {
            try require(try rd.field(cursor+32,4) == Data("NXSB".utf8) && rd.u32(cursor+36) == 4096
                        && rd.u64(cursor+40) == logical/4096, "Project APFS superblock mismatch")
        }
        end = pos+size
        cursor += Int(size)
        try require(cursor <= rd.count, "truncated Project extent")
    }
    try require(cursor == rd.count, "unexpected packed disk or trailing data")
    try require(rd.has("org.erhai.boot-healthy") && rd.has("/opt/erhai/bin/boot-switch")
                && rd.has("clear-attempts") && rd.has("TurnipMetal.bundle"), "missing Project components")
    return seed
}

func checkTrust(_ tc: Data) throws {
    try require(try tc.u32(0) == 4 && tc.u32(4) == 20, "wrong trust cache table")
    let offsets = try (1...4).map { try tc.u32(4*$0) } + [tc.count]
    for i in 0..<4 {
        let start = offsets[i], size = offsets[i+1]-start
        try require(try size > 24 && tc.u32(start) == 2 && size == 24+24*tc.u32(start+20),
                    "bad trust cache module")
    }
    // The three published v4 OS layers are immutable. Project identities vary by local build.
    let apple = try tc.field(offsets[1],tc.count-offsets[1])
    try require(digest(apple) == "b402b07507d977be810665d9bce98e9da2af435b3e6834092dc7e408e532e8b0",
                "unsupported system trust layers")
}

func checkKernel(_ kc: Data, ota: Bool, version: String, readOnly: Bool = true) throws {
    try require(try kc.u32(0) == 0xfeedfacf && kc.u32(4) == 0x0100000c
                && kc.u32(12) == 12 && kc.u32(20) <= kc.count-32, "expected arm64 MH_FILESET")
    let key = Data("<key>_PrelinkInfoDictionary</key>".utf8)
    guard let r = kc.range(of:key), !readOnly || kc.range(of:key,in:r.upperBound..<kc.endIndex) == nil,
        let start = kc.range(of:Data("<plist".utf8),options:.backwards,
        in:kc.startIndex..<r.lowerBound), let end = kc.range(of:Data("</plist>".utf8),
        in:r.upperBound..<kc.endIndex), end.upperBound-start.lowerBound < 8*1024*1024,
        let table = try PropertyListSerialization.propertyList(from:kc[start.lowerBound..<end.upperBound],
            format:nil) as? [String:Any],
        let rows = table["_PrelinkInfoDictionary"] as? [[String:Any]] else {
        throw Refusal("invalid KC driver inventory")
    }
    let prefix = "org.erhai.driver."
    var expected = Set("""
    ARMPlatformStandIn NativeUfs NativeRamBlock NativeGopDisplay SoftwareAES ErhaiBootMailbox Sm8750Gpu
    Sm8750Video ErhaiButtons Sm8750Thermal ErhaiTouch Sm8750Policy Sm8750Dwc3 Sm8750Wifi Sm8750WifiEthernet
    Sm8750AirLink Sm8750Bluetooth ErhaiAdsp ErhaiAudio ErhaiAudioOutput Backlight Sm8750Dpu Sm8750Torch
    Sm8750Sensors Sm8750Camera ErhaiPower Sm8750Dp Sm8750UsbHost Sm8750XhciHost Sm8750UsbHostStackA2
    """.split(whereSeparator: { $0.isWhitespace }).map { prefix + $0 })
    let local = expected
    var dependencies = 0
    var touchDMA = false
    for row in rows {
        guard let id = row["CFBundleIdentifier"] as? String else { throw Refusal("unnamed kernel module") }
        if readOnly, let libraries = row["OSBundleLibraries"] {
            guard let deps = libraries as? [String:Any] else { throw Refusal("invalid libraries for \(id)") }
            for (name,dependency) in deps where name.hasPrefix(prefix) {
                try require(local.contains(name) && dependency as? String == version,
                            "unexpected dependency \(id) -> \(name)")
                dependencies += 1
                if id == prefix + "ErhaiTouch" && name == prefix + "ARMPlatformStandIn" { touchDMA = true }
            }
        }
        if !id.hasPrefix(prefix) { continue }
        if readOnly, let compatible = row["OSBundleCompatibleVersion"] {
            try require(compatible as? String == version, "unexpected compatible version for \(id)")
        }
        try require(expected.remove(id) != nil && row["CFBundleVersion"] as? String == version
                    && row["CFBundleShortVersionString"] as? String == version, "unexpected driver \(id)")
    }
    try require(expected.isEmpty, "incomplete TM02 driver set")
    if readOnly && inspectionOnly.contains(version) {
        // verify-base also accepts an OTA profile. Only Touch DMA adds a local edge.
        try require((!ota || touchDMA) && dependencies == (touchDMA ? 48 : 47), "incomplete local dependencies")
    }
    var tags = ["Y700 PTN3222: host=", "Y700 UCSI: sibling", "Y700 FSA4480 addr=", "Y700 DIO4480 port ",
                "Y700 host: refused", "Y700 handoff: quiesced", "Y700 DP: event=", "Y700DPAudio",
                "DPU DSC8 FEC", "2ppc/LM4+5", "Y700Amp: AW88461 stereo IDs 2308/2308",
                "ADC1/ADC2 and DEC0/DEC1 active", "GC08A8", "S5KJNS", "Y700 verified sensor stream on",
                "Y700 supply: input=", "Y700 PAN: port=", "Y700Power: short press", "Y700Sdhc: resume",
                "Y700Native: mirror=", "Y700 Hall: subscribe", "TurnipMetal", "y700_touch_path"]
    if ota {
        tags += ["EldenEspDisk", "elden_esp_rw_lease", profile, "Y700ColdPanelReady",
                 "Y700DPSleepGuard", "Y700HostSleepGuard", "EldenChargeCtrlEnabled", "EldenFwCtrlClearAllowed",
                 "Y700GuardValid", "Y700BootAttempts", "Y700MacosAttempts", "Y700DiskBytes",
                 "native-ufs-suspend-cancel", "sm8750-sleep-cancel"]
    }
    for mark in tags { try require(kc.has(mark), "missing kernel marker: \(mark)") }
    for mark in ["SC820CS","SC1300CS","SmartSens","ErhaiAudio: AW88261","all six AW88261","ErhaiAudio: amp probe bus"] {
        try require(!kc.has(mark), "foreign board module: \(mark)")
    }
}

@discardableResult
func checkBundle(_ bytes: Data, ota: Bool, liveSize: UInt64? = nil) throws -> UInt64 {
    try inspectBundle(bytes, ota:ota, liveSize:liveSize, readOnly:false).seed
}

func inspectBundle(_ bytes: Data, ota: Bool, liveSize: UInt64? = nil, readOnly: Bool) throws
    -> (seed:UInt64, version:String) {
    try require((minBoot...maxBoot).contains(bytes.count), "BOOT.BIN outside 80..300 MiB")
    let sizes = try (0..<4).map { try bytes.u32(4*$0) }
    try require(sizes.allSatisfy { $0 > 0 } && sizes.reduce(1040,+) == bytes.count, "bad DarwinBoot sizes")
    let head = try bytes.field(16,1024).cstring()
    try require(head.utf8.count < 896, "CommandLine exceeds TM02 header budget")
    let kc = try bytes.field(1040,sizes[0])
    let dt = try bytes.field(1040+kc.count,sizes[1])
    let rd = try bytes.field(1040+kc.count+dt.count,sizes[2])
    let tc = try bytes.field(bytes.count-sizes[3],sizes[3])
    guard dt.has("lenovo,elden"), dt.has("qcom,sm8750"),
          let version = firmwareVersion(try dt.property("system-firmware-version"),readOnly:readOnly) else {
        throw Refusal("unsupported TB322FC firmware")
    }
    try checkArguments(head+" "+dt.property("erhai-boot-args"), ota:ota)
    let seed = try checkRamdisk(rd,liveSize:liveSize)
    try checkTrust(tc)
    try checkKernel(kc, ota:ota, version:version, readOnly:readOnly)
    return (seed,version)
}
