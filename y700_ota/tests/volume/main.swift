// SPDX-License-Identifier: BSD-2-Clause-Patent
// No device discovery, block access, lease, mailbox, or live boot paths in this fixture.
import Foundation
import Darwin

func run() throws {
    let args = CommandLine.arguments
    let crash = args.count == 6 && args[1].hasPrefix("crash-")
    try require(args.count == 5 || crash, "expected phase, private directory and local images")
    let base = URL(fileURLWithPath:args[2], isDirectory:true)
    try require(base.lastPathComponent.hasPrefix("fixture-") && UUID(uuidString:String(base.lastPathComponent.dropFirst(8))) != nil,
                "expected isolated fixture")
    let f = BootFiles(root:base)
    let a = try regularBytes(URL(fileURLWithPath:args[3]))
    let b = try regularBytes(URL(fileURLWithPath:args[4]))
    let seed = try checkBundle(a,ota:true)
    try checkBundle(b,ota:true,liveSize:seed)
    let id = exampleIdentity()
    let tx = try Transaction(before:a,target:b,identity:id,expected:digest(b),free:1<<30)
    let back = try Transaction(before:nil,target:a,identity:id,expected:digest(a),free:1<<30)
    if crash {
        let oldBackup = try regularBytes(URL(fileURLWithPath:args[5]))
        try checkBundle(oldBackup,ota:true,liveSize:seed)
        try require(oldBackup != a && oldBackup != b, "need three distinct images")
        try FileManager.default.createDirectory(at:base,withIntermediateDirectories:false)
        try FileManager.default.createDirectory(at:f.folder,withIntermediateDirectories:true)
        let restoring = args[1] == "crash-restoreStaged"
        try writeNew(f.id,id)
        try writeNew(f.boot,restoring ? b : a)
        if args[1] != "crash-staged" { try writeNew(f.prev,restoring ? a : oldBackup) }
        let plan = try Transaction(before:restoring ? nil : a,target:restoring ? a : b,identity:id,
                                   expected:digest(restoring ? a : b),free:1<<30,
                                   rollbackPrimary:f.primaryState(),previous:f.previousState())
        try plan.commit(f,checkpoint:{ phase in
            let name = restoring ? "crash-restoreStaged" : "crash-\(phase)"
            // No Swift unwinding or deletion of this process's staging files.
            if args[1] == name && (!restoring || phase == .staged) { Darwin._exit(86) }
        }) {}
        throw Refusal("crash checkpoint not reached")
    }
    enum Interruption: Error { case revoked }
    let truncated = Data(b.prefix(4096))
    func checkTruncated() throws {
        try require(try f.identity() == id && f.primaryState() == .present(digest(truncated)),
                    "interrupted rollback changed the primary")
        try verifiedReadback(f.prev,expected:digest(a))
    }
    switch args[1] {
    case "interrupt":
        try FileManager.default.createDirectory(at:base,withIntermediateDirectories:false)
        try FileManager.default.createDirectory(at:f.folder,withIntermediateDirectories:true)
        try writeNew(f.id,id)
        try writeNew(f.boot,a)
        var promoting = false
        do {
            try tx.commit(f,beforePromotion:{ promoting = true }) {
                if promoting { throw Interruption.revoked }
            }
            throw Refusal("unexpected successful promotion")
        } catch Interruption.revoked {
            // PREV is committed. The main file must still hold the old image.
            try back.verify(f)
        }
    case "after-interrupt":
        try back.verify(f)
    case "apply":
        try back.verify(f)
        let retry = try Transaction(before:a,target:b,identity:id,expected:digest(b),free:1<<30,
                                    previous:f.previousState())
        try retry.commit(f,checkpoint:{ phase in
            try require(phase == .staged || phase == .primaryReplaced, "unexpected PREV rewrite")
        }) {}
    case "verify":
        try tx.verify(f)
    case "restore":
        try tx.verify(f)
        try back.commit(f) {}
    case "truncate-and-interrupt":
        try back.verify(f)
        // Keep a copy outside EFI. Faults only touch the synthetic fixture.
        try FileManager.default.moveItem(at:f.boot,to:base.appendingPathComponent("saved.bin"))
        try writeNew(f.boot,truncated)
        do {
            try back.commit(f,beforePromotion:{ throw Interruption.revoked }) {}
            throw Refusal("unexpected rollback promotion")
        } catch Interruption.revoked {
            try checkTruncated()
        }
    case "after-rollback-interrupt":
        try checkTruncated()
    case "retry-rollback":
        try checkTruncated()
        try back.commit(f) {}
    case "missing", "empty":
        try back.verify(f)
        try FileManager.default.moveItem(at:f.boot,to:base.appendingPathComponent(args[1]+".bin"))
        if args[1] == "empty" { try writeNew(f.boot,Data()) }
        try require(try f.primaryState() == (args[1] == "empty" ? .empty : .missing), "incorrect primary fixture")
        try back.commit(f) {}
    case "invalid-backup":
        try back.verify(f)
        let saved = f.folder.appendingPathComponent("saved-prev.bin")
        try FileManager.default.moveItem(at:f.prev,to:saved)
        try writeNew(f.prev,truncated)
        var rejected = false, requestedWrite = false
        do { try back.commit(f) { requestedWrite = true } }
        catch is Refusal { rejected = true }
        try require(rejected && !requestedWrite, "damaged backup accepted or write requested")
        try verifiedReadback(f.boot,expected:digest(a))
        try verifiedReadback(f.prev,expected:digest(truncated))
        try replace(saved,f.prev)
        try back.verify(f)
    case "final":
        try back.verify(f)
        // A second restore must not try to write, even on a read-only volume.
        try back.commit(f,beforePromotion:{ throw Refusal("unexpected rollback write") }) {
            throw Refusal("unexpected rollback renewal")
        }
    default:
        throw Refusal("unknown phase")
    }
    let names = try FileManager.default.contentsOfDirectory(atPath:f.folder.path)
    try require(Set(names) == Set(["IDENTITY.BIN","BOOT.BIN","BOOT.PREV.BIN"]), "unexpected files")
    print("PASS FAT32",args[1],a.count,b.count)
}
do { try run() } catch { fputs("FAIL \(error)\n",stderr); exit(1) }
