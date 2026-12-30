# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Rebuild / verify the FC direct LE scan source stage. No device or radio I/O."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess as sp
import sys
import tempfile
HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[2]; sys.path.insert(0,str(HERE.parents[1]/"v100"))
import fc_radio
SOURCE=Path(fc_radio.BOARD)
CHANGED={
    "ErhaiBtHciShim.h":("70e9ef17e080c70bb608ddb20074cd74f3ce1f19c84516878d815791187327c7","05885f7a8ceaec9aa19476501a074bfe536a736859c10f36a5fd994da28582d7"),
    "tests/hci_shim.cpp":("600cbfd7f4ad3566830e68b00175e9bc419458af3d443c67d3692485fa3e9c23","88c89da76093e443c9e81d232cdcdcab570f267a2a933a25acb1a0405a6ca86f"),
}
KEPT={
    "Sm8750Bluetooth.cpp":"102d95c6fc8e75db7602fb2b3ee77123b3db84232a417469ec867608ade46b8f",
    "H4TxPolicy.h":"e0842e63483d46cc8c1e170d4d1cf6732851aed86c67650c4bc9c17c73534acb",
    "LeScanPolicy.h":"d0c8a02d660454b81f5a6f71473f88c99dadb51a837959b872d43f1264bd1146",
}
def digest(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def validate(bt,version):
    for k,h in {**KEPT,**{k:v[version] for k,v in CHANGED.items()}}.items():
        p=bt/k
        if p.resolve()!=p or digest(p)!=h: raise ValueError("wrong FC scan source: "+k)
def compile_run(bt,src,exe,marker=None):
    cxx=os.getenv("Y700_HOST_CXX",os.getenv("CXX","c++"))
    flags=["-std=c++17","-O1","-Wall","-Wextra","-Werror","-fsanitize=address,undefined","-fno-sanitize-recover=all"]
    if sys.platform.startswith("linux"): flags.append("-no-pie")
    sp.run([cxx,*flags,"-I",bt,"-I",exe.parent,src,"-o",exe],check=True)
    r=sp.run([exe],text=True,stdout=sp.PIPE,stderr=sp.STDOUT,timeout=90)
    if marker:
        code,line=marker
        if r.returncode!=code or r.stdout.splitlines()!=[line]: raise RuntimeError(f"unexpected result {r.returncode}: "+r.stdout)
    elif r.returncode or any(x in r.stdout for x in ("runtime error:","ERROR: AddressSanitizer","ERROR: LeakSanitizer")):
        raise RuntimeError(f"failed {src.name} ({r.returncode}): "+r.stdout)
    print(r.stdout,end="",flush=True)
    return r.stdout
def run(out):
    # Source-only legacy stage uses one fixed public FC git object (no target builder or system files).
    out=out.resolve();out.mkdir(parents=True,exist_ok=False)
    with tempfile.TemporaryDirectory(prefix="tm110-bluetooth-") as tmp:
        work=Path(tmp).resolve(); before=fc_radio.stage(ROOT,work/"before");validate(before,0)
        shutil.copytree(work/"before",out/"source",symlinks=True);after=out/"source"/SOURCE
        # The output tree is new and private to this invocation. Fail on mismatched paths or content.
        validate(after,0)
        sp.run(["git","apply","--no-index","--whitespace=error",HERE/"fc-scan.patch"],cwd=after,check=True,
               env={**os.environ,"GIT_CEILING_DIRECTORIES":str(after.parent)})
        validate(after,1)
        for src,errors in ((before,1136),(after,0)):
            compile_run(src,HERE/"scan-replay.cpp",work/"run",(int(bool(errors)),f"FC H4 direct scan cases=198 checks=3134 mismatches={errors}"))
        for src,errors in ((before,24),(after,0)):
            body=(src/"Sm8750Bluetooth.cpp").read_text()
            begin="      const bool drainPending ="
            end="(rxNow && gB.port.rawHave < gB.port.rawCap));"
            if body.count(begin)!=1 or body.count(end)!=1:raise ValueError("unexpected FC worker selection")
            (work/"worker.inc").write_text(body[body.index(begin):body.index(end)+len(end)]+"\n")
            compile_run(src,HERE/"worker-replay.cpp",work/"run",(int(bool(errors)),f"FC H4 actual worker cases=8 checks=72 mismatches={errors}"))
        completed={}
        for t in ("hci_shim","h4_att_mtu_replay","h4_decoder_replay"):
            completed[t]=compile_run(after,after/"tests"/(t+".cpp"),work/"run")
    result={"status":"PASS","scope":"FC H4 host source; no RF, device power, kernel or firmware test",
            "cases":198,"checks":3134,"control_mismatches":1136,"candidate_mismatches":0,
            "worker":{"cases":8,"checks":72,"control_mismatches":24,"candidate_mismatches":0},
            "source_base":fc_radio.FC_HEAD,"changed":CHANGED,"unchanged_worker":KEPT,"regressions":completed}
    (out/"fc-scan-result.json").write_text(json.dumps(result,indent=2)+"\n")
    return result
if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__);p.add_argument("--out",type=Path,required=True)
    run(p.parse_args().out)
