// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026 chenyuhao0628 and contributors. See ../LICENSES/legion-y700-gen4-macos.txt.
import Foundation
import Darwin

let usage = """
y700-ota verify BOOT.BIN --expected-sha256 HEX
y700-ota verify-base BOOT.BIN --expected-sha256 HEX  (offline baseline diagnostics only)
y700-ota status
y700-ota apply BOOT.BIN --expected-sha256 HEX
y700-ota rollback --expected-sha256 HEX  (digest of BOOT.PREV.BIN)
"""
func main(_ args: [String]) throws {
    if args == ["--help"] || args == ["-h"] { print(usage); return }
    if args == ["status"] { try status(); return }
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
