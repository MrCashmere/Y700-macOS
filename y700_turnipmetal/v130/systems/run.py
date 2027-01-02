# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""500 deterministic, unique, source-level FC thermal telemetry regressions."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shlex
import subprocess as sp
import sys
import stage
import service_test
HERE = Path(__file__).resolve().parent

def sha(p): return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def case_list():
    rows = []
    def row(kind, name, inputs, expected):
        idx = 3011 + len(rows)
        rows.append(dict(round=idx, name=name, kind=kind, input=list(inputs), expected=list(expected)))
    values = [-2048,-2047,-2000,-1000,-256,-10,-1,0,1,31,100,250,419,520,749,799,800,849,850,851,1099,1100,1249,1250,2047]
    # Test signed endpoints, ordinary sensor values, all FC trip vicinity values,
    # VALID priority, errors, retry budget, and unrelated high bits.
    for t in values:
        a = t & 4095
        b, c = (a+1)&4095, (a+2)&4095
        v = 1 << 21
        # Table oracle is fixed by pattern, not a reimplementation of decoder.
        patterns = [
            ("first-valid", [v|a,b,c],t,1),
            ("second-valid",[b,v|a,c],t,2),
            ("third-valid",[b,c,v|a],t,3),
            ("early-valid-before-late",[v|a,v|b,v|c],t,1),
            ("adjacent-first-pair-highbits",[a|0x10000,a|0x80000,c],t,3),
            ("adjacent-last-pair-highbits",[b,a|0x40000,a|0x80000],t,3),
            ("nonadjacent-repeat",[a,b,a],-2049,3),
            ("all-inconsistent",[a,b,c],-2049,3),
            ("third-valid-beats-first-pair",[b,b,v|a],t,3),
            ("three-matching",[a,a,a],t,3),
        ]
        for label,words,temp,retries in patterns:
            row("raw",f"tsens-{label}-signed-{t:+d}",words,[temp,retries])

    # All before/after availability masks, with rising and falling/negative
    # telemetry variants. Each tick includes non-passive hot sensors; they
    # cannot enter the passive CPU/GPU property. Adjacent out-of-range index
    # and controller #3 likewise cannot pollute the aggregate.
    def poll_frame(mask, vals):
        triples=[]
        for d,(value,last) in enumerate(zip(vals,[12,4,8])):
            sample=value if mask & (1<<d) else -2049
            other=value-1 if mask & (1<<d) and value > -2048 else -2049
            triples += [(d,0,2047),(d,last+1,2047),(d,last,other),(d,1,sample),(d,2,-2049)]
        triples += [(3,1,2047),(4,1,2047)]
        return triples
    def oracle(mask, vals):
        p=[(vals[i]&0xffffffff) if mask&(1<<i) else "missing" for i in range(3)]
        p.append((max(vals[:2])&0xffffffff) if mask&3==3 else "missing")
        return p + [2, sum(x!="missing" for x in p)+1]
    for first in range(8):
        for second in range(8):
            for label,before,after in (
                ("mixed-negative-rising",[-2048,0,850],[-1,851,2047]),
                ("positive-then-signed-fall",[1250,1100,849],[0,-2048,-1]),
            ):
                f0,f1=poll_frame(first,before),poll_frame(second,after)
                assert len(f0)==len(f1)
                inputs=[len(f0)] + [v for trip in f0+f1 for v in trip]
                row("poll",f"registry-{first:03b}-to-{second:03b}-{label}",inputs,
                    oracle(first,before)+oracle(second,after))

    # Real fastLevelGet from staged Scmi.h reads a synthetic register in RAM.
    # Software target publication is attempted between level and target
    # reads; only the fast branch may hold the fake guard. Slow fallback is
    # deliberately not described as coherent. Each target level through the
    # table is exercised, including noncontiguous SCMI keys.
    reqs=[0,1,2,4,5,6,8,9,11,12,14,15]
    for kind in range(10):
        for req in reqs:
            ceil=(req+3)%16; fw=req; slow=req; err=0; label=""
            if kind == 0: label="fast-current-matches"
            elif kind==1: label="fast-current-lagging"; fw=(req+15)%16
            elif kind==2: label="fast-current-ahead";fw=(req+1)%16
            elif kind==3: label="fast-invalid-key";fw=16
            elif kind==4: label="fast-readonly-ceiling";fw=(req+1)%16
            elif kind==5: label="slow-success"
            elif kind==6: label="slow-unsupported";slow=-1;err=-1
            elif kind==7: label="slow-invalid-level";slow=-1
            elif kind==8: label="slow-readonly-ceiling"
            elif kind==9: label="slow-timeout";slow=-1;err=-101
            fast=kind<5; use_target=kind not in (4,8)
            cur = (-1 if fw==16 else fw) if fast else slow
            status = (-2 if fw==16 else 0) if fast else (err or (-2 if slow<0 else 0))
            final_target=(req+1)%16
            observed_target=(req if fast else final_target) if use_target else ceil
            expected=[cur,status,observed_target,int(fast),int(fast),int(not fast),
                      int(use_target),int(fast and use_target),final_target]
            row("level",f"scmi-{label}-target-{req}",[kind,req,fw,ceil,slow,err],expected)
    for kind in (10,11):
        row("level",f"scmi-missing-guard-{'writable' if kind==10 else 'readonly'}",
            [kind,6,6,12,6,0],[-1,-2,12,0,0,0,0,0,6])
    assert len(rows) == 500 and len({r["name"] for r in rows}) == 500
    return rows

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--system",type=Path,required=True)
    ap.add_argument("--out",type=Path,required=True)
    ap.add_argument("--legacy",type=Path,default=os.environ.get("Y700_TM130_LEGACY"))
    ap.add_argument("--elden",type=Path,default=os.environ.get("Y700_ELDEN_SOURCE"))
    a=ap.parse_args()
    if not a.legacy or not a.elden: ap.error("--legacy / --elden (or environment equivalents) are required")
    if a.out.is_symlink() or a.out.exists(): ap.error("fresh direct output required")
    out=a.out.resolve()
    thermal=stage.stage_fc(a.system,out,legacy=a.legacy,elden=a.elden)
    cxx=shlex.split(os.environ.get("CXX","c++"))
    compiler=sp.check_output([*cxx,"--version"],text=True).splitlines()[0]
    flags=["-std=c++20","-O1","-g","-Wall","-Wextra","-Werror","-fsanitize=address,undefined","-fno-sanitize-recover=all","-I",str(thermal)]
    exe=out/"probe"
    sp.run([*cxx,*flags,str(HERE/"probe.cpp"),"-o",str(exe)],check=True)
    cases=case_list()
    packet="".join(f'{r["kind"]} {r["round"]} '+ " ".join(map(str,r["input"]))+"\n" for r in cases)
    env=dict(os.environ)
    env.setdefault("ASAN_OPTIONS","detect_leaks=1:halt_on_error=1")
    env.setdefault("UBSAN_OPTIONS","halt_on_error=1:print_stacktrace=1")
    proc=sp.run([exe],input=packet,text=True,capture_output=True,env=env,timeout=60,check=True)
    (out/"probe.stderr").write_text(proc.stderr)
    lines=proc.stdout.splitlines()
    if len(lines)!=500: raise ValueError("probe did not produce 500 records")
    for r,line in zip(cases,lines):
        parts=line.split()
        if int(parts[0])!=r["round"]: raise ValueError("mismatched round")
        r["actual"]=[x if x=="missing" else int(x) for x in parts[1:]]
        r["status"]="PASS" if r["actual"]==r["expected"] else "FAIL"
    rounds=out/"rounds.jsonl"
    rounds.write_text("".join(json.dumps(r,sort_keys=True)+"\n" for r in cases))
    failures=[r for r in cases if r["status"]!="PASS"]
    service_results=service_test.execute(thermal,cxx,flags,env,a.legacy)
    for value in service_results.values(): value["sha256"]=sha(out/value["log"])
    receipt=dict(service_regression=service_results,source_sha256={f.name:sha(f) for f in [thermal/"FcTelemetry.h",thermal/"Sm8750Thermal.cpp",thermal/"ErhaiThermalBoard.h",thermal/"Scmi.h",HERE/"probe.cpp",HERE/"stage.py",HERE/"run.py",HERE/"service_test.py",stage.ROOT/"y700_turnipmetal/test_thermal.cpp",stage.ROOT/"y700_turnipmetal/test_poll.inc",out/"Sm8750Thermal.before.cpp"]},
        staged_source_tree_note="legacy FC board stage with 1.3 telemetry adaptation",system=stage.SYSTEM,legacy=stage.LEGACY,elden=stage.ELDEN,compiler=compiler,flags=flags,sanitizer="ASan+UBSan; leak behavior follows recorded ASAN_OPTIONS",sanitizer_env={k:env[k] for k in ("ASAN_OPTIONS","UBSAN_OPTIONS")},rounds_sha256=sha(rounds),pass_count=500-len(failures),fail_count=len(failures),physical_target="NOT RUN",native_iokit="NOT BUILT")
    (out/"receipt.json").write_text(json.dumps(receipt,sort_keys=True,indent=2)+"\n")
    print(f'{receipt["pass_count"]}/500 FC telemetry host cases, R3011–R3510')
    if failures:
        print(json.dumps(failures[:3],indent=2)); sys.exit(1)
if __name__=="__main__": main()
