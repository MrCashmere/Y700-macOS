#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Build + run the actual pinned compiler against software Vulkan (Linux). Never links an Apple binary."""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess as sp
import sys
import run

# Explicit names, not "there were tests, so everything passed".
FOCUSED = [
    "test_builtins.Builtins.test_round_signed_zero","test_builtins.Builtins.test_bfloat_arithmetic",
    "test_builtins.Builtins.test_bfloat_vector","test_builtins.Builtins.test_bfloat_remainders",
    "test_builtins.Builtins.test_bfloat_multiply_add","test_memory.Clears.test_of_as_much_as_a_buffer_says",
    "test_stages.CodedTextures.test_sample_ending_at_the_bias", "test_stages.CodedTextures.test_sample_still_requires_the_bias",
    "test_atomics.Orders.test_what_the_gpu_is_told","test_atomics.Refusals.test_what_the_gpu_does_not_have",
    "test_plugin.Refusals.test_leave_a_line_in_the_log"
]

def main():
    p=argparse.ArgumentParser(description=__doc__)
    for arg in ("turnipmetal","mesa","llvm","out"):
        p.add_argument("--"+arg,type=Path,required=True)
    p.add_argument("--mesa-pair",action="store_true",help="controlled host comparison of Mesa with/without the 0060–0067 aggregate")
    p.add_argument("--previous",type=Path,help="optional fixed 1.0.1 source: compare old and new AIR front ends on the same Mesa")
    p.add_argument("--suite",choices=("focused","all"),default="all")
    a=p.parse_args()
    llvm=a.llvm.resolve(); mesa=a.mesa.resolve()
    out=a.out.resolve();out.mkdir(parents=True,exist_ok=False)
    root,_=run.cohort(a.turnipmetal.resolve(),out)
    if run.git(mesa,"rev-parse",run.MESA+"^{commit}").decode().strip()!=run.MESA:
        raise ValueError("wrong Mesa object")
    if not (llvm/"lib/libLLVMBitReader.a").is_file() or sp.check_output([llvm/"bin/llvm-config","--version"],text=True).strip()!="21.1.8":
        raise ValueError("LLVM 21.1.8 static development prefix required")
    lab=out/"lab"
    evidence={"turnipmetal":run.NEW,"mesa":run.MESA,"llvm":"21.1.8","scope":"host software Vulkan, not FC hardware","suite":a.suite}
    dest=out/"lavapipe-result.json"
    env=dict(run.offline(),METAL_COMPILER_LAB=str(lab),LLVM=str(llvm),LLVM_AS=str(llvm/"bin/llvm-as"),
             PYTHONDONTWRITEBYTECODE="1",LP_NATIVE_VECTOR_WIDTH="256",PATH=str(llvm/"bin")+os.pathsep+os.environ["PATH"])
    def step(key,argv,cwd):
        with (out/(key+".log")).open("w") as log:
            exitcode=sp.run(argv,cwd=cwd,env=env,stdout=log,stderr=sp.STDOUT).returncode
        evidence[key]={"exit":exitcode,"log_sha256":run.sha(out/(key+".log"))}
        dest.write_text(json.dumps(evidence,indent=2)+"\n")
        if exitcode: raise RuntimeError(f"{key} failed: {out/(key+'.log')}")
    step("build",[sys.executable,"-B",root/"tests/compiler/build.py",mesa,llvm,lab],root)
    tests=root/"tests/compiler"
    args=["discover","-v","-s","."] if a.suite=="all" else ["-v",*FOCUSED]
    step("air",[sys.executable,"-B","-m","unittest",*args],tests)
    log=(out/"air.log").read_text()
    count=re.findall(r"^Ran (\d+) tests? in ",log,re.M)
    # Some parameterized suites synthesize individual cases within one method.
    if not log.rstrip().endswith("\nOK") or len(count)!=1 or int(count[0])!=(225 if a.suite=="all" else len(FOCUSED)):
        raise ValueError("incomplete, unexpected or skipped test suite")
    evidence["air"]["test_count"]=int(count[0])
    if a.previous:
        import compare
        # Compilation helper inherits CC, JOBS etc. Feed the same pinned environment as the initial build.
        before=dict(os.environ)
        try:
            os.environ.update(env)
            evidence["paired"]=compare.exercise(a.previous.resolve(),root,llvm,lab,out,env)
        finally:
            os.environ.clear();os.environ.update(before)
    if a.mesa_pair:
        import mesa_pair
        evidence["mesa_pair"]=mesa_pair.exercise(root,llvm,lab,out,env)
    evidence["status"]="PASS"
    dest.write_text(json.dumps(evidence,indent=2)+"\n")
    print(json.dumps(evidence,indent=2))
if __name__=="__main__": main()
