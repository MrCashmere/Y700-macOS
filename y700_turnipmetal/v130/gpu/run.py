#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Run production FC capability hook + actual G130 kernel core on host model."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys

HERE = Path(__file__).resolve().parent

def sha(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()

def asan_options():
    current=os.environ.get("ASAN_OPTIONS","detect_leaks=1:halt_on_error=1")
    mode=os.environ.get("TM130_GPU_MODEL_NO_LSAN","0")
    if mode not in {"0","1"}: raise ValueError("TM130_GPU_MODEL_NO_LSAN must be 0 or 1")
    if mode=="1":
        current=":".join(x for x in current.split(":") if not x.startswith("detect_leaks="))
        current=(current+":" if current else "")+"detect_leaks=0"
    return current

def run(argv, cwd, log=None):
    env = {**os.environ, "ASAN_OPTIONS":asan_options(), "UBSAN_OPTIONS":os.environ.get("UBSAN_OPTIONS","halt_on_error=1"), "LC_ALL":"C"}
    with (open(log, "w") if log else open(os.devnull, "w")) as output:
        subprocess.run(list(map(str,argv)), cwd=cwd, env=env, stdout=output, check=True, timeout=180)

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--graphics", type=Path, required=True)
    p.add_argument("--out", type=Path, required=True)
    args=p.parse_args()
    g=args.graphics.resolve(); out=args.out.resolve()
    if out.is_relative_to(g) or out.exists():
        raise SystemExit("out must be new and outside graphics source")
    if sha(g/"driver/FcCapabilityPolicy.h") != sha(HERE/"FcCapabilityPolicy.h"):
        raise SystemExit("staged production policy hook mismatch")
    cap=(g/"driver/Capabilities.mm").read_text()
    for required in ("fc130gpu::supportsFamily(isCompositor(), family, families", "fc130gpu::supportsFeatureSet(set,", "fc130gpu::supportsXR10(isCompositor())"):
        if cap.count(required)!=1: raise SystemExit("production capability call missing")
    # Exercise the actual family membership initializer from staged driver.
    names=re.search(r"constexpr MTLGPUFamily families\[\]\s*=\s*\{(.*?)\};",cap,re.S)
    if not names: raise SystemExit("family initializer not found")
    body=re.sub(r"/\*.*?\*/","",names.group(1),flags=re.S)
    entries=[s.strip() for s in body.split(",") if s.strip()]
    identities={**{"MTLGPUFamilyApple"+str(v):1000+v for v in range(1,10)},
        **{"MTLGPUFamilyCommon"+str(v):3000+v for v in range(1,4)},
        "MTLGPUFamilyMac2":2002,"MTLGPUFamilyMetal3":5001,"MTLGPUFamilyMetal4":5002}
    values=[]
    for entry in entries:
        if entry in identities: values.append(identities[entry])
        elif re.fullmatch(r"MTLGPUFamily\([0-9]+\)",entry): values.append(int(entry[13:-1]))
        else: raise SystemExit("unknown staged family enum: "+entry)
    if len(values)!=len(set(values)):raise SystemExit("duplicate family declaration")
    out.mkdir()
    (out/"family_values.inc").write_text("constexpr unsigned g130Families[] = {"+",".join(map(str,values))+"};\n")
    host=out/"host"; obj=out/"obj";obj.mkdir()
    for header in ("IOKit/IOTypes.h","IOKit/IOReturn.h","IOKit/IOLib.h","IOKit/IOBufferMemoryDescriptor.h","libkern/c++/OSObject.h"):
        f=host/header; f.parent.mkdir(parents=True,exist_ok=True); f.write_text('#include "GpuHost.h"\n')
    cc=shlex.split(os.environ.get("CC","cc")); cxx=shlex.split(os.environ.get("CXX","c++"))
    flags=["-O1","-DGPU_HOST_TEST","-Wall","-Wextra","-Werror","-fsanitize=address,undefined","-fno-sanitize-recover=all","-isystem",str(host),"-Itests/kernel/fake","-Itests/kernel","-Ikernel","-Ikernel/ArmSmmu4K","-I.","-Idriver","-I"+str(out)]
    inputs=list(sorted((g/"kernel/ArmSmmu4K").glob("*.c")))
    cpp=[g/"kernel"/("Gpu"+part+".cpp") for part in ["Device","Memory","Residency","Scheduler","Space","SurfaceCache"]]+[g/"tests/kernel/HostSched.cpp"]
    commands=[]
    def build(argv):
        commands.append(list(map(str,argv)));run(argv,g)
    objects=[]
    for f in inputs+cpp:
        o=obj/(f.stem+".o"); objects.append(o)
        build([*(cc if f.suffix==".c" else cxx),"-std=c11" if f.suffix==".c" else "-std=c++23",*flags,"-c",f,"-o",o])
    # Re-run G130 stock upstream model suite against exactly the same objects.
    for testname in ["gpu-device","sparse-memory"]:
        t=out/testname
        build([*cxx,"-std=c++23",*flags,g/("tests/kernel/"+testname+".cpp"),*objects,"-pthread","-o",t])
        buildcmd=[str(t)];commands.append(buildcmd);run(buildcmd,g,out/(testname+".log"))
    t=out/"rounds"
    build([*cxx,"-std=c++23",*flags,HERE/"rounds.cpp",*objects,"-pthread","-o",t])
    commands.append([str(t)]);run([t],g,out/"rounds.jsonl")
    rounds=[json.loads(line) for line in (out/"rounds.jsonl").read_text().splitlines()]
    assert [row["round"] for row in rounds]==list(range(1511,2011))
    assert len({r["name"] for r in rounds})==500
    assert all(r["status"]=="PASS" and r["expected"]==r["actual"] for r in rounds)
    receipt={"scope":"G130 real kernel core host Rig + staged production FC family/XR10 policy; native ObjC/macOS GPU hardware not linked or run",
       "rounds":len(rounds),"first":1511,"last":2010,"ASan":"enabled","UBSan":"enabled","LSan":("explicitly disabled by invocation" if "detect_leaks=0" in asan_options() else "enabled in successful process"),
       "cc":subprocess.check_output(cc+["--version"],text=True).splitlines()[0],"cxx":subprocess.check_output(cxx+["--version"],text=True).splitlines()[0],
       "python":sys.version.split()[0],"commands":commands,
       "sources":{str(f.relative_to(g)):sha(f) for f in sorted(set(inputs+cpp+[g/"gpu_abi.h",g/"tests/kernel/GpuRig.h",g/"driver/Capabilities.mm",g/"driver/FcCapabilityPolicy.h",g/"tests/kernel/IOSurfaceModel.h",g/"tests/kernel/GpuHost.h",g/"tests/kernel/gpu-device.cpp",g/"tests/kernel/sparse-memory.cpp"]))},
       "harness":{f.name:sha(f) for f in [HERE/"rounds.cpp",Path(__file__),HERE/"overlay.py",HERE/"fixture.py",HERE/"FcCapabilityPolicy.h"]},
       "asan_options":asan_options(),"gpu_model_no_lsan":os.environ.get("TM130_GPU_MODEL_NO_LSAN","0"),
       "lsan_upstream_contract":"tests/host-tests.toml kernel case explicitly ASAN_OPTIONS=detect_leaks=0",
       "sha256":{p.name:sha(p) for p in [out/"rounds.jsonl",out/"gpu-device.log",out/"sparse-memory.log",t]}}
    (out/"receipt.json").write_text(json.dumps(receipt,indent=2,sort_keys=True)+"\n")
    print("R1511–R2010: 500/500 verified; upstream kernel and sparse tests passed")
if __name__=="__main__":main()
