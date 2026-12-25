// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026 chenyuhao0628 and contributors.
// Adapted from tools/EldenOta/elden-ota.swift. See ../LICENSES/legion-y700-gen4-macos.txt.
import Foundation
import Darwin
import zlib
import CryptoKit

func osError(_ message: String) -> Refusal {
    Refusal(message + ": " + String(cString: strerror(errno)))
}

// Keep verified input bytes in memory. Reopening a pathname supplied to a privileged
// updater for a second copy could silently switch the source after validation.
func regularBytes(_ file: URL, maximum: Int = maxBoot, uncached: Bool = false) throws -> Data {
    let fd = open(file.path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC)
    guard fd >= 0 else { throw osError("open \(file.lastPathComponent)") }
    defer { close(fd) }
    var st = stat()
    try require(fstat(fd,&st) == 0 && st.st_mode & S_IFMT == S_IFREG && st.st_size > 0
                && st.st_size <= maximum, "invalid regular file: \(file.lastPathComponent)")
    if uncached && fcntl(fd,F_NOCACHE,1) != 0 { throw osError("F_NOCACHE") }
    var bytes = Data(count:Int(st.st_size))
    try bytes.withUnsafeMutableBytes { (buf: UnsafeMutableRawBufferPointer) in
        var p = 0
        while p < buf.count {
            let n = read(fd,buf.baseAddress!+p,min(1024*1024,buf.count-p))
            if n < 0 && errno == EINTR { continue }
            guard n > 0 else { throw Refusal("short read: \(file.lastPathComponent)") }
            p += n
        }
    }
    var check = stat()
    try require(fstat(fd,&check) == 0 && check.st_size == st.st_size, "file size changed")
    return bytes
}

func flush(_ fd: Int32) throws {
    if fcntl(fd,F_FULLFSYNC) == 0 { return }
    guard [ENOTSUP,EINVAL,ENOTTY].contains(errno), fsync(fd) == 0 else { throw osError("flush") }
}

func writeNew(_ file: URL, _ data: Data) throws {
    let fd = open(file.path, O_CREAT | O_EXCL | O_RDWR | O_CLOEXEC | O_NOFOLLOW, 0o600)
    guard fd >= 0 else { throw osError("exclusive create \(file.lastPathComponent)") }
    var complete = false
    defer { close(fd); if !complete { _ = unlink(file.path) } }
    try data.withUnsafeBytes { (buf: UnsafeRawBufferPointer) in
        var p = 0
        while p < buf.count {
            let n = write(fd,buf.baseAddress!+p,min(1024*1024,buf.count-p))
            if n < 0 && errno == EINTR { continue }
            guard n > 0 else { throw osError("write \(file.lastPathComponent)") }
            p += n
        }
    }
    try flush(fd)
    complete = true
}

func verifiedReadback(_ file: URL, expected: String) throws {
    let actual = digest(try regularBytes(file,uncached:true))
    try require(actual == expected, "readback mismatch: \(file.lastPathComponent)")
}

func replace(_ from: URL, _ to: URL) throws {
    let directory = to.deletingLastPathComponent()
    try require(from.deletingLastPathComponent() == directory, "cross-directory replacement")
    let fd = open(directory.path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC)
    guard fd >= 0 else { throw osError("directory") }
    defer { close(fd) }
    guard rename(from.path,to.path) == 0 else { throw osError("rename \(to.lastPathComponent)") }
    // Some FAT drivers only implement volume-wide metadata sync.
    if fsync(fd) != 0 {
        guard [EINVAL,ENOTSUP,ENOTTY].contains(errno) else { throw osError("sync directory") }
        sync()
    }
}

func validateIdentity(_ bytes: Data) throws {
    try require(bytes.count == 64 && bytes.prefix(8) == Data([68,82,73,68,2,0,0,0]), "expected DRID v2")
    let crc = bytes.withUnsafeBytes { raw in crc32(0,raw.bindMemory(to:UInt8.self).baseAddress,60) }
    try require(try bytes.u32(60) == crc && bytes[8..<16].contains(where: { $0 != 0 })
        && bytes[16] & 1 == 0 && bytes[16..<22].contains(where: { $0 != 0 })
        && bytes[22..<28].allSatisfy { $0 == 0 } && bytes[55..<60].allSatisfy { $0 == 0 }
        && bytes[28..<55].allSatisfy { (48...57).contains($0) || (65...90).contains($0) }, "invalid DRID v2")
}

struct BootFiles {
    let root: URL
    var folder: URL { root.appendingPathComponent("EFI/DARWIN",isDirectory:true) }
    var boot: URL { folder.appendingPathComponent("BOOT.BIN") }
    var prev: URL { folder.appendingPathComponent("BOOT.PREV.BIN") }
    var id: URL { folder.appendingPathComponent("IDENTITY.BIN") }
    // Exclusive per-attempt names avoid colliding with orphaned staging files after a reset.
    private let nonce = String(UUID().uuidString.prefix(6))
    var backupTemp: URL { folder.appendingPathComponent("YB"+nonce+".TMP") }
    var bootTemp: URL { folder.appendingPathComponent("YT"+nonce+".TMP") }

    // A missing or zero-length primary is recoverable from PREV. Ordinary read
    // errors must stop the update. Never treat an I/O failure as an absent file.
    func primaryState() throws -> PrimaryState { try snapshot(boot) }
    func previousState() throws -> PrimaryState { try snapshot(prev) }
    private func snapshot(_ file: URL) throws -> PrimaryState {
        let label = file == prev ? "PREV" : "primary"
        var info = stat()
        if lstat(file.path,&info) != 0 {
            if errno == ENOENT { return .missing }
            throw osError(label+" metadata")
        }
        try require(info.st_mode & S_IFMT == S_IFREG, "invalid "+label+" file type")
        if info.st_size == 0 { return .empty }
        if info.st_size <= maxBoot { return .present(digest(try regularBytes(file,uncached:true))) }
        try require(file == boot,"oversized PREV, inspect before updating")
        // A damaged primary can be larger than the accepted image limit.
        // Fingerprint it for conflict detection without treating it as a target.
        try require(info.st_size <= 1<<30, "primary exceeds ESP capacity")
        let fd = open(boot.path,O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC)
        guard fd >= 0 else { throw osError("primary snapshot") }
        defer { close(fd) }
        var current = stat()
        try require(fstat(fd,&current) == 0 && current.st_mode & S_IFMT == S_IFREG
                    && current.st_ino == info.st_ino && current.st_size == info.st_size
                    && fcntl(fd,F_NOCACHE,1) == 0, "cannot snapshot oversized primary")
        var hash = SHA256(), remaining = Int(info.st_size)
        var buffer = Data(count:1024*1024)
        while remaining > 0 {
            let count = try buffer.withUnsafeMutableBytes { ptr -> Int in
                let n = read(fd,ptr.baseAddress!,min(remaining,ptr.count))
                if n < 0 && errno == EINTR { return 0 }
                guard n > 0 else { throw Refusal("short primary snapshot") }
                hash.update(bufferPointer:UnsafeRawBufferPointer(rebasing:ptr[..<n]))
                return n
            }
            remaining -= count
        }
        try require(fstat(fd,&current) == 0 && current.st_size == info.st_size, "primary size changed")
        return .present(hex(hash.finalize()))
    }

    func identity() throws -> Data {
        let data = try regularBytes(id,maximum:64,uncached:true)
        try validateIdentity(data)
        return data
    }

    func checkLoader() throws {
        let loader = root.appendingPathComponent("EFI/UniXNU/UniXNU.efi")
        try require(digest(try regularBytes(loader,maximum:1024*1024,uncached:true))
            == "722e2781d42243295b9cec57051ab9a608d45bded46b856ef9185f0931e16095",
            "unknown UniXNU loader or rollback policy")
    }
}

enum PrimaryState: Equatable {
    case missing, empty, present(String)
}

struct Transaction {
    enum Phase: CaseIterable { case staged, backupStaged, backupReplaced, primaryReplaced }
    let before: Data?       // nil means restoring PREV, which must remain untouched.
    let target: Data
    let identity: Data
    let beforeHash: String?
    let afterHash: String
    let primaryAtInspection: PrimaryState?
    let previousAtInspection: PrimaryState?
    let rotatePrevious: Bool
    let requiredFree: UInt64

    init(before: Data?, target: Data, identity: Data, expected: String, free: UInt64,
         rollbackPrimary: PrimaryState? = nil, previous: PrimaryState? = nil) throws {
        try validateIdentity(identity)
        let a = before.map(digest), b = digest(target)
        try require(b == expected, "mismatched target SHA-256")
        try require(a != b, "same BOOT.BIN, refusing to rotate PREV")
        try require(a == nil || previous != .present(b),
                    "requested image is already PREV, use rollback with its trusted SHA-256")
        // After an interrupted rotation, PREV may already be a complete copy
        // of the healthy primary. Never rewrite this fallback just to retry.
        previousAtInspection = previous
        rotatePrevious = a != nil && previous != a.map(PrimaryState.present)
        requiredFree = UInt64((rotatePrevious ? (before?.count ?? 0) : 0) + target.count) + 32*1024*1024
        try require(free >= requiredFree,
                    "not enough free space for staging and 32 MiB margin, inspect leftover staging files")
        self.before = before
        self.target = target
        self.identity = identity
        self.beforeHash = a
        self.afterHash = b
        self.primaryAtInspection = a.map(PrimaryState.present) ?? rollbackPrimary
    }

    // Staging, backup rotation and primary replacement have different failure
    // boundaries. Neither live filename is removed, even under storage pressure.
    func commit(_ f: BootFiles, beforePromotion: () throws -> Void = {},
                confirmAccess: () throws -> Void = {}, confirmLease: () throws -> Void = {},
                checkpoint: (Phase) throws -> Void = { _ in },
                renew: () throws -> Void) throws {
        let initial = try primaryAtInspection ?? f.primaryState()
        let prior = try previousAtInspection ?? (beforeHash == nil ? .present(afterHash) : f.previousState())
        func confirmPrimary() throws {
            try require(try f.primaryState() == initial, "primary changed during transaction")
            try require(try f.identity() == identity, "identity changed during transaction")
        }
        func confirmPrevious() throws {
            try require(try f.previousState() == prior, "PREV changed since preflight")
        }
        try confirmPrimary()
        try confirmPrevious()
        if beforeHash == nil && initial == .present(afterHash) { return }
        try require(beforeHash == nil || prior != .present(afterHash),
                    "requested image is already PREV, use rollback with its trusted SHA-256")
        try renew()
        try writeNew(f.bootTemp,target)
        var staged = true
        defer { if staged { _ = unlink(f.bootTemp.path) } }
        try checkpoint(.staged)
        try verifiedReadback(f.bootTemp,expected:afterHash)
        if rotatePrevious, let old = before, let a = beforeHash {
            try renew()
            try writeNew(f.backupTemp,old)
            var backupStaged = true
            defer { if backupStaged { _ = unlink(f.backupTemp.path) } }
            try checkpoint(.backupStaged)
            func confirmBackupSwitch() throws {
                try confirmPrimary()
                try confirmPrevious()
                try verifiedReadback(f.backupTemp,expected:a)
                try verifiedReadback(f.bootTemp,expected:afterHash)
            }
            try renew()
            try confirmAccess()
            try confirmBackupSwitch()
            try beforePromotion()
            // A session reservation can block on an unrelated filesystem.
            // Re-read both candidate and destination before either switch.
            try confirmBackupSwitch()
            try confirmLease()
            try replace(f.backupTemp,f.prev)
            backupStaged = false
            try checkpoint(.backupReplaced)
            try verifiedReadback(f.prev,expected:a)
        }
        func confirmPrimarySwitch() throws {
            try confirmPrimary()
            try verifiedReadback(f.prev,expected:beforeHash ?? afterHash)
            try verifiedReadback(f.bootTemp,expected:afterHash)
        }
        try renew()
        try confirmAccess()
        try confirmPrimarySwitch()
        if !rotatePrevious {
            try beforePromotion()
            try confirmPrimarySwitch()
        }
        try confirmLease()
        try replace(f.bootTemp,f.boot)
        staged = false
        try checkpoint(.primaryReplaced)
        try verify(f)
    }

    func verify(_ f: BootFiles) throws {
        try verifiedReadback(f.boot,expected:afterHash)
        try verifiedReadback(f.prev,expected:beforeHash ?? afterHash)
        try require(try f.identity() == identity, "identity mismatch after replacement")
    }
}
