# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""R431--R470: ordinary native bridge CPU-side state, import cache, queue, worker and shader request helpers.
Compiles original checked-in headers directly. Never loads the ObjC frontend or sends compiler requests.
The cache's surface-retain count and worker Host are deterministic test doubles; no real CoreFoundation
retains, IOKit, GPU commands, native thread policy changes, Mesa compilation or runtime timing claim.
"""
import hashlib
import json
import os
from pathlib import Path
import subprocess

FROM = "y700-macos/userland/metal/NativeMetal"
CASES = [
    ("RenderStateCache.h", "R431 same pipeline on separate render encoders keeps independent forwarding"),
    ("RenderStateCache.h", "R432 pipeline and depth-stencil share pointer identities but separate state and nil transitions"),
    ("RenderStateCache.h", "R433 multi-viewport invalidation must not invalidate scissor state"),
    ("RenderStateCache.h", "R434 multi-scissor invalidation must not invalidate viewport state"),
    ("RenderStateCache.h", "R435 cull/winding/fill interleavings preserve valid raster tuple across unsupported requests"),
    ("RenderStateCache.h", "R436 independent changes in all four scissor fields affect forwarding"),
    ("RenderStateCache.h", "R437 independent changes in all four blend channels affect forwarding"),
    ("RenderStateCache.h", "R438 depth bias/slope/clamp each participate in forwarding"),
    ("RenderStateCache.h", "R439 asymmetric stencil front/back states and symmetric override transitions"),
    ("RenderStateCache.h", "R440 simultaneous viewport and scissor invalidation leaves unrelated draw state cached"),
    ("SurfaceImportCache.h", "R441 imported surfaces with equal addresses but different identities stay separate"),
    ("SurfaceImportCache.h", "R442 surface relocated to another address retains a distinct import record"),
    ("SurfaceImportCache.h", "R443 same surface/address with resized byte range retains a distinct import record"),
    ("SurfaceImportCache.h", "R444 nonmonotonic host timestamp does not prematurely reclaim an orphan"),
    ("SurfaceImportCache.h", "R445 replacement buffer adopts new surface retain state and returns old object"),
    ("SurfaceImportCache.h", "R446 zero orphan budget clears only orphaned imports, not externally retained surface"),
    ("SurfaceImportCache.h", "R447 mixed count and byte pressure prefers older large orphan"),
    ("SurfaceImportCache.h", "R448 equally aged orphans under byte pressure have deterministic key ordering"),
    ("SurfaceImportCache.h", "R449 force-all flush appends to pending release list without calling retain observer"),
    ("SurfaceImportCache.h", "R450 previously orphaned surface regains retain then starts a fresh grace interval"),
    ("QueuePriority.h", "R451 foreground and background winning priorities can come from different logical queues"),
    ("QueuePriority.h", "R452 shared identical priority requests survive one queue removal"),
    ("QueuePriority.h", "R453 destroying queues reveals remaining priority then empty defaults"),
    ("QueuePriority.h", "R454 provisional logical queue priority and caller rollback restore aggregate"),
    ("QueuePriority.h", "R455 foreground precedence across all valid queue pairs with background priority tracked separately"),
    ("RenderWorkerScheduling.h", "R456 pre-existing workers apply captured policy once and skip redundant adoption (mock Host)"),
    ("RenderWorkerScheduling.h", "R457 duplicate registration releases only extra thread right (mock Host)"),
    ("RenderWorkerScheduling.h", "R458 worker added after adoption inherits captured policy (mock Host)"),
    ("RenderWorkerScheduling.h", "R459 transient reference capture failure can recover on a later adoption (mock Host)"),
    ("RenderWorkerScheduling.h", "R460 only failed worker policy application retried, policy not recaptured (mock Host)"),
    ("RenderWorkerScheduling.h", "R461 full worker table rejects extra right then replaces retired slot (mock Host)"),
    ("OopCompilerHelpers.h", "R462 stitched shader constant resolution sorts all declaration permutations"),
    ("OopCompilerHelpers.h", "R463 identical alias declarations at same index serialize once"),
    ("OopCompilerHelpers.h", "R464 indexed constant shadows named input in either input order"),
    ("OopCompilerHelpers.h", "R465 highest 16-bit constant index and all value lengths preserve payload with zeroed tail"),
    ("OopCompilerHelpers.h", "R466 missing required constant clears prior/partial specialization and next request recovers"),
    ("OopCompilerHelpers.h", "R467 mixed packed constant bytes from resolved outputs preserve LE index and type"),
    ("OopCompilerHelpers.h", "R468 serializer clears partial output for zero-length value, then valid retry produces fresh table"),
    ("OopCompilerHelpers.h", "R469 specialized compiler-request buffer reuse respects renamed and unrenamed relocation layout"),
    ("OopCompilerHelpers.h", "R470 versioned shader language switch from per-platform Metal 2 to common Metal 3/4"),
]

def run(ctx):
    here = Path(__file__).resolve().parent
    out = ctx.out / "graphics"
    out.mkdir()
    src = ctx.root / FROM
    probe = here / "graphics_probe.cpp"
    raw = out / "graphics.compile.log"
    compiler = os.environ.get("Y700_HOST_CXX", os.environ.get("CXX", "c++"))
    cmd = [compiler, "-std=c++17", "-O1", "-g", "-fsanitize=undefined",
           "-fno-sanitize-recover=all", "-Wall", "-Wextra", "-Werror",
           "-I", str(src), str(probe), "-o", str(out / "graphics_probe")]
    with raw.open("wb") as log:
        log.write(("$ " + " ".join(cmd) + "\n").encode()); log.flush()
        subprocess.run([compiler, "--version"], stdout=log, stderr=subprocess.STDOUT, check=True, timeout=30)
        subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=120)
    with (out / "graphics.runtime.log").open("wb") as fd:
        subprocess.run([str(out / "graphics_probe")], stdout=fd, stderr=subprocess.STDOUT,
                       env=dict(os.environ, UBSAN_OPTIONS="halt_on_error=1"), check=True, timeout=30)
    rows = {}
    for line in (out / "graphics.runtime.log").read_text().splitlines():
        n, a, e = line.split("\t")
        if int(n) in rows:
            raise ValueError("duplicate graphics round")
        rows[int(n)] = (json.loads(a), json.loads(e))
    if sorted(rows) != list(range(431,471)):
        raise ValueError("wrong graphics round inventory")
    # Production callsites are source evidence only; they are NOT compiled or executed.
    frontend = src / "NativeBridgeMetalFrontend.mm"
    text = frontend.read_text()
    symbols = ["_stateCache.updatePipeline", "gHeldImports.touch", "gHeldImports.prune",
               "gQueuePriorities.add", "gQueuePriorities.remove", "render_scheduling::Workers",
               "nbResolveStitchedConstants", "nbSerializeFunctionConstants",
               "nbBuildSpecializedFunctionRequest", "nbLanguageStandard"]
    lines = {}
    for symbol in symbols:
        lines[symbol] = [i for i,line in enumerate(text.splitlines(), 1) if symbol in line]
        if not lines[symbol]: raise ValueError("production source callsite missing: "+symbol)
    def sha(p): return hashlib.sha256(p.read_bytes()).hexdigest()
    (out / "graphics.provenance.json").write_text(json.dumps({
        "compiled_original_headers": {str(p.relative_to(ctx.root)): sha(p)
                for p in sorted({src / k for k,t in CASES})},
        "probe_sha256": sha(probe),
        "source_only_not_compiled": {str(frontend.relative_to(ctx.root)): {
             "sha256": sha(frontend), "callsites_line_numbers": lines}},
        "scope": __doc__, "compiler_log_sha256": sha(raw),
        "runtime_log_sha256": sha(out / "graphics.runtime.log"),
        "sanitizer": "UBSan only; not ASan or LSan",
    }, indent=2, ensure_ascii=False) + "\n")
    for i,(name,title) in enumerate(CASES,431):
        a,e = rows[i]
        ctx.row(i,title,str(Path(FROM)/name),a,e)
