# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Version 1. Only host translation units, selected hunks on c5dee36, no build tree."""
import hashlib
import os
from pathlib import Path
import re
import subprocess as sp

PINS = {
    15: "c5dee36fa8637bc6b558168fc0609f5ae8750547",
    16: "99d7077fe9ae0889d7c428395dc91a27b5b6fb83",
    17: "8ba1bacd308cd8c9f370867ffa0f331450a854c4",
}
# Origin: yzddmr6/onepluspad-2pro-macos. Each diff is against the named commit's first parent.
DUAL = (
    "73bc7f8e54421dad989219dae704a376ed019956",
    "36ccd54cbf95214201bcbf854df371bafff8b50b",
    "19c12ee3e2acbd3283c2b4ced7d79657b587a40f",
    "5da7f91fac9ae70af74ccc9bdc9b4e1389a817fc",
    "36f58d442ab08ef309bca43b0f0159d3625ff56c",
    "4ed267bfc65514c384e6f02a1fe332a98132e163",
    "bcaafbf08dd0f2b084041f6eb39f2107753de257",
    "f99b98645db8e18ee6d8fb98bd5b01a1d869f067",
    "2fadf2172ed4e25fd434c6df49229d4e129ddb00",
)
QUAD = (
    "a0d964f39b6f92831e8b160e5161e81ffeb3bf82",
    "5ca2df502bffcb0a1819a04634dde0d76adffa60",
    "757a6e4c649299b687058f41986e65d0aba957fa",
)
ISOLATE = ("2ae812f9f3a8dda68d0eb09ce31c2d97a6aeb5cb", "4cd6dacbcc50d372d4d5e208cdf5b3ada6054697")
FIXES = ("12d6a760514a02b61c578e32b2fedfd3046a4dc9", "6b597dda59d1e8caa67d33fba2a33ab60e009820")
BASE_SHA256 = "ea09bd6e152e51e816e75f07e97f77a9b8003c44b981e988dbd49759153b7054"

GPU = "drivers/soc/gpu/"
G = GPU + "Sm8750Gpu/"
A, C, T = G + "adreno830/", G + "core/", GPU + "tests/"
K, P = G + "kits/ArmSmmu4K/", G + "kits/AdrenoPM4/"
START, BOARD = A + "Adreno830Start.cpp", G + "board/Sm8750Gpu.cpp"
ABI, DEVICE = G + "gpu_abi.h", T + "gpu-device.cpp"
C_FILES = [K + "ArmSmmu4K" + s + ".c" for s in ("Context", "Paged", "Program")] + [P + "AdrenoPM4.c"]
CORE = [C + "Gpu" + s + ".cpp" for s in ("Device", "Memory", "Residency", "Scheduler", "Space", "SurfaceCache")]
CONTEXT = [A + "NativeAdreno" + s + ".cpp" for s in ("GpuContext", "GmuContext", "Ring", "SmmuContext")]
POWER = [A + "A830PowerState.cpp", A + "A830Recovery.cpp"]
IRQ = [A + s + ".cpp" for s in ("A830Irq", "A830Fence", "Adreno830Status")]
CP = [A + "A830Cp.cpp", A + "NativeAdrenoPwrup.cpp"]
HOST = A + "tests/A830HostSched.cpp"
RINGS = A + "A830Rings.cpp"
BASE = [
    *C_FILES, *CORE, *CONTEXT, *POWER, *IRQ, *CP, HOST, START, BOARD, ABI, GPU + "GpuFrame.h",
    *(f.rsplit(".", 1)[0] + ".h" for f in C_FILES + CORE + CONTEXT + POWER + IRQ + CP + [HOST]
      if f != C + "GpuResidency.cpp"),
    K + "ArmSmmu4K.h", C + "GpuTimeline.h", C + "GpuPlatform.h",
    *(A + s + ".h" for s in ("A830Clock", "A830Dcvs", "A830Governor", "A830HwInit", "A830Idle", "A830Regs",
                              "A830RsccSnap", "A830Sched", "A830SelfTest", "A830Suspend", "Adreno830Board",
                              "tests/XnuMemoryFixture", "tests/Adreno830HostClock", "tests/A830PowerFakes")),
    *(A + "platform/sm8750/Sm8750" + s + ".h" for s in ("GpuPower", "Rpmh", "Tsens")),
    *(T + s for s in ("GpuHost.h", "GpuRig.h", "IOSurfaceModel.h", "cx-interrupt.cpp", "hang-recovery.cpp")),
    DEVICE,
]
POWER_TEST = A + "tests/test_a830powerstate.cpp"
STAGES = ("base15", "fix15", "dual16", "quad17", "flags16", "isolate17")


def inputs():
    parent = Path(__file__).resolve().parents[3]
    return {15: parent/'turnip-upstream-015', 16: parent/'turnip-comparison-016', 17: parent/'turnip-comparison-017'}


def git(tree, *args):
    return sp.check_output(["git", "--no-replace-objects", "-C", tree, *args], text=True,
                           env=dict(os.environ, GIT_ALLOW_PROTOCOL="", GIT_NO_LAZY_FETCH="1", GIT_OPTIONAL_LOCKS="0"))


def fingerprint(files):
    h = hashlib.sha256()
    for name, body in sorted(files.items()):
        h.update(name.encode() + b"\0" + hashlib.sha256(body.encode()).digest())
    return h.hexdigest()


def once(text, old, new):
    if not old or text.count(old) != 1:
        raise ValueError(f"expected one match for {old[:100]!r}")
    return text.replace(old, new)


def part(text, start, stop):
    i = text.index(start)
    return text[i:text.index(stop, i + len(start))]


def apply(files, tree, sha):
    """Exact context only. No fuzz, offset guesses, index or worktree writes."""
    paths = [*BASE, RINGS, A + "A830Rings.h"]
    diff = git(tree, "diff", "--no-color", "--no-textconv", "--no-ext-diff", "--no-renames",
               "--diff-algorithm=myers", "--no-indent-heuristic", "--src-prefix=a/", "--dst-prefix=b/",
               "-U3", sha + "^", sha, "--", *paths)
    if not diff.startswith("diff --git "):
        raise ValueError(f"empty delta {sha}")
    for block in diff.split("diff --git ")[1:]:
        name = block.splitlines()[0].split(" b/")[1]
        if name not in paths:
            raise ValueError(name)
        chunks = re.split(r"^@@ .*?@@[^\n]*\n", block, flags=re.M)[1:]
        if not chunks:
            raise ValueError(f"no text hunks in {name}")
        for chunk in chunks:
            lines = chunk.splitlines(keepends=True)
            old = "".join(line[1:] for line in lines if line[0] in " -")
            new = "".join(line[1:] for line in lines if line[0] in " +")
            # Keep the v15 busy watchdog, its validation and tests. Only adopt the
            # attribution change and its case matrix from a0d964f.
            if sha == QUAD[0]:
                if name == A + "A830Recovery.h" or (name == A + "A830Recovery.cpp" and "rops_.plan(" not in old):
                    continue
                if name == T + "hang-recovery.cpp" and "ticksUntilHang(" in old:
                    continue
            if not old and name not in files and name in (RINGS, A + "A830Rings.h"):
                files[name] = new
            else:
                try:
                    files[name] = once(files[name], old, new)
                except ValueError as error:
                    raise ValueError(f"{sha} {name}") from error


def strict(files):
    # Keep the original wire contract, including the reject path for bit zero.
    def edit(path, old, new):
        files[path] = once(files[path], old, new)

    edit(C + "GpuDevice.cpp", "ib.flags&~unsigned(GpuIbBegins)", "ib.zero")
    edit(C + "GpuScheduler.cpp", "        if(i && ib.flags&GpuIbBegins)count+=ring.between(words_+count);\n", "")
    edit(C + "GpuScheduler.h", "MaxIbs*(4+NativeAdrenoRingBetweenWords)", "MaxIbs*4")
    ring = A + "NativeAdrenoRing"
    edit(ring + ".cpp", part(files[ring + ".cpp"], "/* A command buffer of Turnip's", "IOReturn NativeAdrenoRing::begin()"), "")
    edit(ring + ".h", part(files[ring + ".h"], "    NativeAdrenoRingBetweenWords", "    NativeAdrenoRingPrologueWords"), "")
    edit(ring + ".h", part(files[ring + ".h"], "    /* For the user words,", "    /* Packets without"), "")
    edit(T + "GpuRig.h", "tag&Rig::Continued?0:uint32_t(GpuIbBegins)", "0")
    # With no marked boundaries the model can only leave at the last IB.
    edit(DEVICE, "Tags{4,20,More,5,21,22}", "Tags{20,More,21,4,5,22}")
    edit(DEVICE, "A job of several command buffers can be left in each of them.",
         "With the v15 ABI, later command buffers have no boundary marker.")
    if any("GpuIbBegins" in body for body in files.values()):
        raise ValueError("unexpected flags in legacy projection")


def checked_budget(files):
    # 6b597dd assumes B >= 2R and a small R. Saturate the recommendation,
    # and admit only by subtraction, including for an inconsistent config.
    h, cpp = C + "GpuDevice.h", C + "GpuResidency.cpp"
    files[h] = once(files[h],
                    "{*out=config_.info;if(!c->render_server)out->budget_bytes-=2*config_.render_reserve;}",
                    """{
        *out=config_.info;
        const uint64_t r=config_.render_reserve;
        if(!c->render_server)out->budget_bytes=r>out->budget_bytes/2?0:out->budget_bytes-2*r;
    }""")
    files[cpp] = once(files[cpp], "if(wired_+bytes+(render_server?0:keptLocked())<=config_.info.budget_bytes)",
                      """const uint64_t budget=config_.info.budget_bytes;
            const uint64_t kept=render_server?0:keptLocked();
            if(wired_<=budget && kept<=budget-wired_ && bytes<=budget-wired_-kept)""")


def pinned(tree, version, path):
    body = (tree / path).read_bytes().decode()
    if body != git(tree, "cat-file", "blob", PINS[version] + ":" + path):
        raise ValueError(f"v0.{version} input mismatch: {path}")
    return body


def consumers(files, tree, version):
    # Match the kernel subset to the same producer and retirement reader. No
    # Vulkan, private Metal classes, IOKit connection or window entry points.
    def source(name):
        return pinned(tree, version, "userland/metal/" + name)

    tu = source("backend/tu_knl_darwin.cc")
    slot = source("backend/kernel.h")
    queue = source("backend/queue.cc")
    finish = source("driver/Submissions.mm" if version == 17 else "driver/Queue.mm")

    def excerpt(body, *parts):
        return body.splitlines()[0] + "\n" + "".join(part(body, a, b) for a, b in parts)
    files["submit.inc"] = excerpt(tu, ("// ---- submission", "static void submit_add_bind("),
                                  ("static_assert(sizeof(GpuIb)", "// ---- device"))
    files["slot.inc"] = excerpt(slot, ("inline uint64_t slot(", "inline bool lost("))
    files["queue.inc"] = excerpt(queue, ("uint64_t completed(const Queue", "static bool wait(GpuPoint"))
    files["finish.inc"] = ("NS_ASSUME_NONNULL_BEGIN\n" +
                           excerpt(finish, ("NSError *gpuIsGone()", "struct QueueTimeline"),
                                   ("struct Submitted {", "using QueueRetirement")) + "NS_ASSUME_NONNULL_END\n")


def project(trees, stage):
    if stage not in STAGES:
        raise ValueError(stage)
    multi = stage not in ("base15", "fix15")
    wire = stage in ("flags16", "isolate17")
    quad = stage in ("quad17", "isolate17")
    fixed = stage == "fix15" or quad
    for v in [15] + ([16] if multi else []) + ([17] if fixed else []):
        if git(trees[v], "rev-parse", "HEAD").strip() != PINS[v]:
            raise ValueError(f"v0.{v} HEAD mismatch")
    files = {p: (trees[15] / p).read_bytes().decode() for p in BASE}
    if fingerprint(files) != BASE_SHA256:
        raise ValueError("v0.15 input digest mismatch")
    original = files[ABI]
    # Same two mock-only changes as 6b6427c and lab.py. A base run only needs v15.
    model = T + "IOSurfaceModel.h"
    files[model] = files[model].replace("deviceCacheForAccelerator(", "findDeviceCache(")
    files[DEVICE] = once(files[DEVICE], "int unknown;", "int unknown = 0;")
    if multi:
        for sha in DUAL:
            apply(files, trees[16], sha)
        if quad:
            for sha in QUAD:
                apply(files, trees[17], sha)
        if stage == "isolate17":
            for sha in ISOLATE:
                apply(files, trees[17], sha)
        if not wire:
            files[ABI] = original
            strict(files)
        files[POWER_TEST] = pinned(trees[16], 16, POWER_TEST)
    if fixed:
        for sha in FIXES:
            apply(files, trees[17], sha)
        checked_budget(files)

    start, board = files.pop(START), files.pop(BOARD)
    if multi:
        rig = T + "GpuRig.h"
        files[rig] = once(files[rig], "    A830Rings rings;", """    A830Rings rings;
    NativeAdrenoSmmuProgrammer testProgrammer() const {return programmer_;}""")
        # The CP fixture otherwise asks for RW even on read-only ring and switch pages.
        files[rig] = once(files[rig], "ArmSmmu4KRead|ArmSmmu4KWrite|ArmSmmu4KPrivileged,false",
                          """ArmSmmu4KRead|ArmSmmu4KPrivileged|
                    (m.buffer-GpuBufferMemptrs<A830Rings::Count?unsigned(ArmSmmu4KWrite):0u),false""")
        files["counters.inc"] = (start.splitlines()[0] + "\n" +
                                 part(start, "uint32_t opLastSubmitted(void *)", "void ropGate("))
        files["probe.inc"] = (start.splitlines()[0] + "\n" +
                              part(start, "/* The self-test's view of the GPU address space", "void probeMaintain("))
    files["snapshot.inc"] = (start.splitlines()[0] + "\n" +
                             part(start, "uint64_t smmuFar(uint64_t bank)", "/* A830CpSmmu:") +
                             part(start, "IOReturn ropReadPipe(", "void powerFaultSink("))
    files["frame.inc"] = (board.splitlines()[0] + "\n" +
                          part(board, 'extern "C" int sm8750_gpu_frame_wait(GpuFrame *frame)\n{',
                               "IOReturn Sm8750Gpu::callPlatformFunction"))
    # These must match their single-purpose donor files byte for byte.
    if multi:
        v = 17 if quad else 16
        exact = [RINGS, A + "A830Rings.h", A + "NativeAdrenoGpuContext.cpp", A + "NativeAdrenoGpuContext.h",
                 A + "A830Irq.cpp", A + "A830PowerState.cpp", C + "GpuTimeline.h"]
        if wire:
            exact += [C + "GpuDevice.cpp", C + "GpuScheduler.h", C + "GpuScheduler.cpp", A + "NativeAdrenoRing.cpp"]
        for path in exact:
            if files[path] != (trees[v] / path).read_bytes().decode():
                raise ValueError(f"v0.{v} differs from the projected source: {path}")
    if multi and stage != "isolate17":
        # Origin: 4cd6dac, GpuJob::waitCount (MIT). Even with connection-wide
        # failure, a skipped writer must not retire ahead of a different
        # connection's write. resolveLocked placed write surfaces first.
        scheduler = C + "GpuScheduler.cpp"
        tail = "all&=met(" if quad else " {"
        files[scheduler] = once(files[scheduler], "!job->skipped && i<job->waits;++i)" + tail,
                                "i<(job->skipped?job->writes:job->waits);++i)" + tail)
        header = C + "GpuScheduler.h"
        files[header] = once(files[header], "it runs nothing and waits for nothing, and still signals",
                             "it waits for preceding writes, runs nothing and still signals")
        device = C + "GpuDevice.cpp"
        files[device] = once(files[device], "runs nothing, waits for nothing and still signals",
                             "runs nothing, waits for preceding writes and still signals")
    version = (17 if quad else 16) if wire else 15
    consumers(files, trees[version], version)
    return files
