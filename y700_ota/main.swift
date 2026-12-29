// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026 chenyuhao0628 and contributors. See ../LICENSES/legion-y700-gen4-macos.txt.
import Foundation
import Darwin

let usage = """
y700-ota verify BOOT.BIN --expected-sha256 HEX
y700-ota verify-base BOOT.BIN --expected-sha256 HEX  (offline baseline diagnostics only)
y700-ota status
y700-ota prepare-scan disk.json --output NEW.json  (local copy only)
y700-ota preflight BOOT.BIN --expected-sha256 HEX --disk-json disk.json  (read-only)
y700-ota apply BOOT.BIN --expected-sha256 HEX
y700-ota rollback --expected-sha256 HEX  (digest of BOOT.PREV.BIN)
"""
func main(_ args: [String]) throws {
    if args == ["--help"] || args == ["-h"] { print(usage); return }
    if args == ["status"] { try status(); return }
    if args.count == 4, args[0] == "prepare-scan", args[2] == "--output" {
        let root = try StoreIdentity.discover(LiveDisk.discover())
        let scan = try regularBytes(URL(fileURLWithPath:args[1]),maximum:4<<20)
        let calibrated = try root.scan(scan,adjust:true)
        _ = try root.scan(calibrated,adjust:false)
        let dest = URL(fileURLWithPath:args[3])
        try root.confirm(StoreIdentity.discover(LiveDisk.discover()))
        try writeNew(dest,calibrated)
        try verifiedReadback(dest,expected:digest(calibrated))
        print("PASS separate scan metadata bytes=\(root.media.bytes) SHNGSEED2=\(root.seedPrefix)")
        return
    }
    if args.count == 6, args[0] == "preflight", args[2] == "--expected-sha256", args[4] == "--disk-json" {
        let root = try StoreIdentity.discover(LiveDisk.discover())
        let scan = try regularBytes(URL(fileURLWithPath:args[5]),maximum:4<<20)
        _ = try root.scan(scan,adjust:false)
        let sha = try checkedDigest(args[3])
        let image = try regularBytes(URL(fileURLWithPath:args[1]))
        try require(digest(image) == sha, "input SHA-256 mismatch")
        let info = try inspectBundle(image,ota:true,liveSize:root.media.bytes,readOnly:true)
        try root.confirm(StoreIdentity.discover(LiveDisk.discover()))
        print("PASS root/scan/BOOT KC/ADT=\(info.version) bytes=\(info.seed) SHNGSEED2=\(root.seedPrefix) read-only")
        return
    }
    if args.count == 3, args[0] == "rollback", args[1] == "--expected-sha256" {
        try update(newImage:nil,expected:checkedDigest(args[2]))
        return
    }
    guard args.count == 4, ["verify","verify-base","apply"].contains(args[0]),
          args[2] == "--expected-sha256" else { throw Refusal(usage) }
    let sha = try checkedDigest(args[3])
    let bytes = try regularBytes(URL(fileURLWithPath:args[1]))
    try require(digest(bytes) == sha, "input SHA-256 mismatch")
    if args[0] == "apply" {
        try checkBundle(bytes,ota:true)
        // Success is printed only after the verified read-only postflight.
        try update(newImage:bytes,expected:sha)
        return
    }
    let (seed,version) = try inspectBundle(bytes,ota:args[0] == "verify",readOnly:true)
    print("PASS \(args[0] == "verify-base" ? "base only" : "OTA profile") KC/ADT=\(version) seed=\(seed) sha256=\(sha)")
}

do { try main(Array(CommandLine.arguments.dropFirst())) }
catch { fputs("STOP: \(error)\n", stderr); exit(1) }
