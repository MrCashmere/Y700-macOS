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
