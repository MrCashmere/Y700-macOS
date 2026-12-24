# SPDX-License-Identifier: GPL-2.0-only
"""Apply the isolated driver delta only to a newly derived, empty work tree."""
from pathlib import Path
import shutil
import subprocess
import sys

here = Path(__file__).resolve().parent
parent = here.parents[1]
out = Path(sys.argv[1]).resolve()
if not out.is_dir() or any(out.iterdir()):
    raise SystemExit('an empty staging directory is required')
subprocess.run([sys.executable, '-B', parent/'bridge.py', out], cwd=out, check=True)
dp = out/'drivers/soc/dp'
for name in ('Dock.h', 'arm.cpp'):
    shutil.copyfile(parent/name, out/name)
for name in ('Profile.h', 'Transport.h', 'Encoder.inc'):
    shutil.copyfile(here/name, dp/name)
subprocess.run(['patch', '-s', '-p1', '-F0', '-i', here/'driver.patch'], cwd=out, check=True)
