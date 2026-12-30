#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Materialize the FC compiler cohort and exercise production scalar lowerings on a host."""
import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import re
import shutil
import subprocess as sp
import tarfile
import tempfile
import tomllib

HERE = Path(__file__).resolve().parent
PREVIOUS = HERE.parents[1] / "v100"
OLD = "20f51840c8c2849e208c6e60def9065c5ec51d14"
NEW = "39d81f482b9b9487c342f113470ca6cd59a47a90"
MESA = "410402205e4a54f6b596f30afbfa48903b2a574b"
PATHS = ("compiler", "mesa", "backend", "tests/compiler", "tools/metal_backend.py",
         "tools/metal_compiler.py", "pins", "shader_abi.h", "nir_commands.h", "gpu_abi.h",
         "SurfacePixels.h", "LICENSE", "LICENSES", "NOTICE")

def offline():
    return dict(os.environ,GIT_NO_LAZY_FETCH="1",GIT_ALLOW_PROTOCOL="",GIT_TERMINAL_PROMPT="0")

def git(repo, *args):
    return sp.check_output(["git", "--no-replace-objects", "-C", repo, *args],env=offline())

def export(repo, pin, paths, dest):
    # No working-tree overlays, untracked products, user filenames or symlinks.
    data = git(repo, "archive", pin, "--", *paths)
    with tarfile.open(fileobj=io.BytesIO(data)) as ar:
        if any(not (m.isfile() or m.isdir()) for m in ar):
            raise ValueError("unexpected non-regular entry")
        ar.extractall(dest, filter="data")

def head(repo, want):
    if git(repo, "rev-parse", "HEAD").decode().strip() != want:
        raise ValueError(f"wrong HEAD; expected {want}")

def sha(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()

def cohort(upstream, out):
    head(upstream, NEW)
    root = out / "compiler-cohort"
    root.mkdir()
    export(upstream, NEW, PATHS, root)
    if tomllib.loads((root / "pins/mesa.lock.toml").read_text())["source"]["commit"] != MESA:
        raise ValueError("unexpected Mesa base")
    if tomllib.loads((root / "pins/metal-compiler.lock.toml").read_text())["llvm"]["version"] != "21.1.8":
        raise ValueError("unexpected LLVM version")
    # Preserve FC's prior compiler concurrency and unsigned-byte ABI correction.
    sp.run(["git", "apply", "--no-index", "--whitespace=error", PREVIOUS / "compiler-jobs.patch"], cwd=root, env={**os.environ, "GIT_CEILING_DIRECTORIES": str(root.parent)}, check=True)
    if "ThreadPoolExecutor" not in (root/"tests/compiler/build.py").read_text():
        raise ValueError("FC job-limit patch not applied")
    p = root / "tests/compiler/gpu.cpp"
    needle = ".align_mul = op->def.bit_size / 8)"
    code = p.read_text()
    if code.count(needle) != 1:
        raise ValueError("unknown compiler test alignment source")
    p.write_text(code.replace(needle, ".align_mul = op->def.bit_size / 8u)"))
    p = root / "tools/metal_backend.py"
    needle = "'display-info=disabled xlib-lease=disabled default_library=static'"
    code = p.read_text()
    if code.count(needle) != 1:
        raise ValueError("unknown Mesa recipe")
    p.write_text(code.replace(needle, "'spirv-tools=disabled display-info=disabled xlib-lease=disabled default_library=static'"))
    # FC-specific final patch must run after all numerical / compiler patches.
    series = root / "mesa/series"
    patches = [s for s in series.read_text().splitlines() if s and not s.startswith("#")]
    if [s[:4] for s in patches[-8:]] != [f"{n:04d}" for n in range(60, 68)] or len(set(patches)) != len(patches):
        raise ValueError("incomplete 0060–0067 cohort")
    local = "9001-fc-empty-work.patch"
    shutil.copyfile(PREVIOUS/local, root/"mesa"/local)
    shutil.copyfile(HERE.parents[2]/"LICENSE",root/"LICENSE-FC")
    shutil.copyfile(HERE.parents[2]/"NOTICE",root/"NOTICE-FC")
    series.write_text(series.read_text().rstrip()+"\n"+local+"\n")
    return root, patches+[local]

def mesa_check(mesa, root, patches, work):
    # Partial source stage: all *existing* old paths touched by the complete patch stack.
    # Newly added files are created by git apply. Untouched Mesa sources are not needed here.
    if git(mesa, "rev-parse", MESA+"^{commit}").decode().strip() != MESA:
        raise ValueError("required Mesa object missing")
    names = sorted({name for f in patches for name in re.findall(r"^--- a/([^\t\n]+)", (root/"mesa"/f).read_text(), re.M)})
    tracked = git(mesa,"ls-tree","-r","--name-only","-z",MESA,"--",*names).decode().split("\0")[:-1]
    tree = work/"mesa-touched"
    tree.mkdir()
    export(mesa, MESA, tracked, tree)
    # Force an independent top-level git context even when the caller places --out inside a repo.
    sp.run(["git","init","--quiet",tree],check=True)
    for f in patches:
        sp.run(["git","apply","--whitespace=nowarn",root/"mesa"/f],cwd=tree,check=True)
    return {"status":"PASS (applied; not a build)", "base":MESA, "patches":len(patches), "base_files":len(tracked),
            "result_sha256":{p.relative_to(tree).as_posix():sha(p) for p in sorted(tree.rglob("*"))
               if p.is_file() and ".git" not in p.relative_to(tree).parts}}

def function(src, prefix):
    start = src.index(prefix)
    i = src.index("{", start)
    depth = 1
    for end in range(i+1, len(src)):
        depth += (src[end] == "{") - (src[end] == "}")
        if not depth:
            return src[start:end+1]+"\n"
    raise ValueError("unbalanced source function: "+prefix)

def replay(old, root, work):
    head(old, OLD)
    before = git(old,"show",OLD+":compiler/builtins.cpp").decode()
    after = (root/"compiler/builtins.cpp").read_text()
    precise = (root/"compiler/precise.cpp").read_text()
    parts = ["namespace baseline {", function(before,"nir_def *roundAway("), "}", "namespace candidate {"]
    for name in ("roundAway","bfloatToFloat","floatToBfloat"):
        parts.append(function(after,"nir_def *"+name+"("))
    parts += ["struct Pair { nir_def *high, *low; };"]
    for prefix in ("nir_def *signOf(", "Pair product(", "nir_def *less(", "nir_def *remainder(", "nir_def *halfRemainder(", "nir_def *bfloatRemainder("):
        parts.append(function(precise,prefix))
    parts.append("}")
    (work/"scalar.inc").write_text("\n".join(parts))
    binary = work/"scalar-replay"
    sp.run([os.environ.get("CXX","c++"),"-std=gnu++20","-Wall","-Wextra","-Werror","-O2",
        "-fno-fast-math","-ffp-contract=off","-fsanitize=undefined","-fno-sanitize-recover=all","-I",work,HERE/"scalar.cpp","-o",binary],check=True)
    result = json.loads(sp.check_output([binary], text=True))
    if result["candidate_failures"] or not result["baseline_round_failures"]:
        raise ValueError(f"unexpected scalar replay: {result}")
    return result

def control_replay(old,root,work):
    src=(root/"compiler/memory.cpp").read_text()
    mem=function(src,"Value Translator::ordered(")+function(src,"nir_deref_instr *Translator::atomicCell(")
    (work/"atomic.inc").write_text(mem)
    def operands(repo):
        # The generated replay includes the production bounds-checked Operands class
        # and exact least-LOD + non-gradient/gather branch from sample().
        ops=function(repo,"struct Operands {")+";"
        body=function(repo,"Value sample(")
        guard=function(body,"auto leastLod = [&]")+ ";"
        tail=function(body,"if (!gather && !gradient)")
        return ops+"\nvoid tail(const Call &c, bool gradient=false,bool gather=false){\n" + (
            "auto*b=c.b(); Operands o{c}; auto &sources=c.t.sources; auto&op=c.t.op; "
            "auto source=[&](auto kind, auto *x){ sources.push_back({kind, x->n}); };\n"
        )+guard+"\n"+tail+"\n}"
    newtext=(root/"compiler/texture.cpp").read_text()
    before=git(old,"show",OLD+":compiler/texture.cpp").decode()
    (work/"texture.inc").write_text("namespace baseline{"+operands(before)+"} namespace candidate{"+operands(newtext)+"}")
    binary=work/"control-replay"
    sp.run([os.environ.get("CXX","c++"),"-std=gnu++20","-Wall","-Wextra","-Werror","-O2","-fsanitize=undefined",
            "-fno-sanitize-recover=all","-I",work,HERE/"control.cpp","-o",binary],check=True)
    result=json.loads(sp.check_output([binary],text=True))
    if result["control_failures"] or not result["baseline_missing_optional_failures"]:
        raise ValueError("unexpected control replay")
    return result

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--turnipmetal",type=Path,required=True)
    p.add_argument("--previous",type=Path,required=True)
    p.add_argument("--mesa",type=Path,help="optional Git repository containing the exact Mesa object; verify complete patch stack")
    p.add_argument("--out",type=Path,required=True,help="new directory, never overwrite")
    a=p.parse_args(); out=a.out.resolve();out.mkdir(parents=True,exist_ok=False)
    root,patches=cohort(a.turnipmetal.resolve(),out)
    with tempfile.TemporaryDirectory(prefix="tm110-graphics-") as t:
        work=Path(t)
        result={"turnipmetal":NEW,"old":OLD,"target":"NOT RUN","lavapipe":"NOT RUN",
                "replay":{**replay(a.previous.resolve(),root,work), **control_replay(a.previous.resolve(),root,work)},
                "mesa":mesa_check(a.mesa.resolve(),root,patches,work) if a.mesa else {"status":"NOT RUN; --mesa absent"}}
    result["cohort_sha256"]={p.relative_to(root).as_posix():sha(p) for p in sorted(root.rglob("*")) if p.is_file()}
    (out/"graphics-result.json").write_text(json.dumps(result,indent=2,sort_keys=True)+"\n")
    print(json.dumps({"files":len(result["cohort_sha256"]),"mesa":result["mesa"]["status"],**result["replay"]},sort_keys=True))
if __name__=="__main__": main()
