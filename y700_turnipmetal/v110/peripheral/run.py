# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Compare the original and adapted real FC training header with a CPU-only scripted AUX bus."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess as sp
import sys
import tempfile
sys.path.insert(0,str(Path(__file__).resolve().parent.parent))
from peripheral import HERE, SUB, match, stage

ROOT=HERE.parents[2]
def verify(old, new):
    old=old.resolve(strict=True); new=new.resolve(strict=True)
    match(old,0); match(new,1)
    cxx=os.getenv("Y700_HOST_CXX",os.getenv("CXX","c++"))
    flags=["-std=c++20","-O1","-Wall","-Wextra","-Werror","-fsanitize=address,undefined","-fno-sanitize-recover=all"]
    if sys.platform.startswith("linux"): flags.append("-no-pie")
    with tempfile.TemporaryDirectory(prefix="tm110-aux-replay-") as tmp:
        t=Path(tmp)
        for dp, errors in [(old,459),(new,0)]:
            sp.run([cxx,*flags,"-I",dp/SUB,HERE/"aux-replay.cpp","-o",t/"replay"],check=True)
            r=sp.run([t/"replay"],stdout=sp.PIPE,stderr=sp.STDOUT,text=True,timeout=90)
            line=f"FC DP AUX cases=195 checks=1920 mismatches={errors}"
            if r.returncode!=int(bool(errors)) or r.stdout.splitlines()!=[line]:
                raise RuntimeError(f"failed FC AUX replay ({r.returncode}): {r.stdout}")
            print(line)

        # Entire staged suites, not a standalone transcription or selected test slice.
        d=new/SUB; dirs=[HERE.parents[1],d,d/"tests",new/"drivers/soc/display/NativeGopDisplay",new,
               ROOT/"y700-macos/drivers/common/include",ROOT/"y700-macos/drivers/soc/usb/Sm8750Dwc3",
               ROOT/"y700_usb3/coexist",ROOT/"y700_usb3",ROOT/"y700_usb3/dp_audio",ROOT/"y700_dp"]
        for file in (d/"tests/dp_d0_host.cpp",d/"tests/dp_edid_aux_stress_host.cpp",d/"tests/dp_d6_handoff_host.cpp"):
            sp.run([cxx,*flags,"-DY700_TURNIP_DP",*(arg for path in dirs for arg in ("-I",path)),
                    file,"-o",t/"group"],check=True)
            sp.run([t/"group"],check=True,timeout=90)
        print("PASS FC staged D0 host incl IRQ relock, full EDID/AUX stress, full D6 handoff")

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--before",type=Path,required=True,help="TM100 FC fully generated display/dp")
    group=p.add_mutually_exclusive_group(required=True)
    group.add_argument("--after",type=Path,help="Already generated TM110 display/dp; read only")
    group.add_argument("--copy-out",type=Path,help="New path; copy the FC stage, adapt it, then verify")
    a=p.parse_args()
    if a.copy_out:
        if a.copy_out.resolve().is_relative_to(a.before.resolve()):
            p.error("--copy-out cannot be inside --before")
        shutil.copytree(a.before,a.copy_out,symlinks=True)
        stage(a.copy_out)
    verify(a.before,a.after or a.copy_out)
if __name__=="__main__":
    main()
