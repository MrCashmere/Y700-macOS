# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Supplement the historical CI plan with real touch/geometry/provenance and FC poll fixtures.

No S130, GPU or device result is claimed by this short gate. Its two historical inputs
are already provisioned by the public-plan runner.
"""
import argparse
import os
from pathlib import Path
import shlex
import shutil
import subprocess as sp
import sys
import tempfile
HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[1]
def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--legacy',type=Path,default=os.environ.get('Y700_TM130_LEGACY',ROOT.parent/'turnip-upstream-015'))
    ap.add_argument('--elden',type=Path,default=os.environ.get('Y700_ELDEN_SOURCE',ROOT.parent/'chenyuhao0628-legion-y700'))
    a=ap.parse_args()
    sys.path.insert(0,str(HERE/'systems'))
    import stage as fc
    import service_test
    legacy=fc.checked_git(a.legacy,fc.LEGACY);elden=fc.checked_git(a.elden,fc.ELDEN)
    os.environ['Y700_ELDEN_SOURCE']=str(elden)
    sys.path.insert(0,str(HERE.parent));import thermal
    cc=shlex.split(os.environ.get('CC','cc'));cxx=shlex.split(os.environ.get('CXX','c++'))
    flags=['-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all']
    with tempfile.TemporaryDirectory() as tmp:
        o=Path(tmp)
        sp.run([*cc,'-std=c11',*flags,ROOT/'Y700Keyboard/test_geometry.c','-lm','-o',o/'keyboard'],check=True);sp.run([o/'keyboard'],check=True)
        sp.run([*cxx,'-std=c++17',*flags,ROOT/'y700_touch_dma/test_double_tap_intent.cpp','-o',o/'touch'],check=True);sp.run([o/'touch'],check=True)
        sp.run([sys.executable,'-B',HERE.parent/'v120/framestudy/test_provenance.py'],check=True)
        sp.run([sys.executable,'-B',HERE/'display/test_malformed.py'],check=True)
        thermal.stage(o,legacy);d=o/'thermal'
        shutil.copyfile(d/'Sm8750Thermal.cpp',o/'Sm8750Thermal.before.cpp');fc.migrate(d)
        results=service_test.execute(d,cxx,['-std=c++17',*flags,'-I',str(d)],os.environ,legacy)
        if set(results)!={'before','after'}:raise ValueError('missing FC service comparison')
        print('PASS FC migrated poll and old service behavior; protection fixtures preserved.')
if __name__=='__main__':main()
