// SPDX-License-Identifier: BSD-2-Clause-Patent
import Foundation
import zlib

func le<T: FixedWidthInteger>(_ value: T) -> Data {
    withUnsafeBytes(of:value.littleEndian) { Data($0) }
}
func exampleIdentity() -> Data {
    var b = Data([68,82,73,68,2,0,0,0]) + Data(repeating:1,count:8)
    b += Data([2,1,1,1,1,1])+Data(repeating:0,count:6)
    b += Data(repeating:65,count:27)+Data(repeating:0,count:5)
    let crc = b.withUnsafeBytes { raw in crc32(0,raw.bindMemory(to:UInt8.self).baseAddress,60) }
    return b+le(UInt32(crc))
}

// Exercise the shipping KC reader without a BOOT, trust layers or a device.
func kernelFixture(_ version: String, ota: Bool = false, duplicate: Bool = false,
                   edit: (inout [[String:Any]]) -> Void = { _ in }) throws -> Data {
    let ids = """
    ARMPlatformStandIn NativeUfs NativeRamBlock NativeGopDisplay SoftwareAES ErhaiBootMailbox Sm8750Gpu
    Sm8750Video ErhaiButtons Sm8750Thermal ErhaiTouch Sm8750Policy Sm8750Dwc3 Sm8750Wifi Sm8750WifiEthernet
    Sm8750AirLink Sm8750Bluetooth ErhaiAdsp ErhaiAudio ErhaiAudioOutput Backlight Sm8750Dpu Sm8750Torch
    Sm8750Sensors Sm8750Camera ErhaiPower Sm8750Dp Sm8750UsbHost Sm8750XhciHost Sm8750UsbHostStackA2
    """.split(whereSeparator: { $0.isWhitespace }).map { "org.erhai.driver." + $0 }
    var rows: [[String:Any]] = ids.map {
        ["CFBundleIdentifier":$0, "CFBundleVersion":version, "CFBundleShortVersionString":version,
         "OSBundleCompatibleVersion":version]
    }
    for i in 0..<47 {
        let j = i % ids.count
        var libs = rows[j]["OSBundleLibraries"] as? [String:String] ?? [:]
        libs[ids[(i+2+i/ids.count) % ids.count]] = version
        rows[j]["OSBundleLibraries"] = libs
    }
    if ota {
        var libraries = rows[10]["OSBundleLibraries"] as! [String:String]
        libraries["org.erhai.driver.ARMPlatformStandIn"] = version
        rows[10]["OSBundleLibraries"] = libraries
    }
    edit(&rows)
    let table = try PropertyListSerialization.data(fromPropertyList:["_PrelinkInfoDictionary":rows],
                                                    format:.xml,options:0)
    let head = le(UInt32(0xfeedfacf)) + le(UInt32(0x0100000c)) + le(UInt32(0)) + le(UInt32(12))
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
    return head + Data(repeating:0,count:16) + table + (duplicate ? table : Data())
        + Data(tags.joined(separator:"\0").utf8)
}
