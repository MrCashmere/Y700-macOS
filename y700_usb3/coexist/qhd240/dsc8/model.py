# SPDX-License-Identifier: GPL-2.0-only
"""Compile the generated hardware paths against the project's existing MMIO fixtures."""
from pathlib import Path
import runpy
import shutil
import subprocess
import sys

here = Path(__file__).resolve().parent
parent = here.parents[1]
out = Path(sys.argv[1]).resolve()
dp = out/'drivers/soc/dp'
if not (dp/'Encoder.inc').is_file() or (out/'test.cpp').exists():
    raise SystemExit('expected a new staging tree from prepare.py')
subprocess.run([sys.executable, '-B', parent/'model.py', out], cwd=out, check=True)
for name in ('Sink.h', 'sink.cpp', 'test.cpp'):
    shutil.copyfile(parent/name, out/name)
for name in ('Lab.h', 'DpuLab.inc', 'Exercise.inc'):
    shutil.copyfile(here/name, out/name)
subprocess.run(['patch', '-s', '-p1', '-F0', '-i', here/'host.patch'], cwd=out, check=True)
test = (out/'test.cpp').read_text()
rig = test[:test.index('void together()')].replace('constexpr unsigned headsetFlags', '[[maybe_unused]] constexpr unsigned headsetFlags')
(out/'test.cpp').write_text(rig + '#include "Exercise.inc"\n')

# Replace the mapping and bus primitive layer only. Retain the DPU startup,
# frame advance, latch verification, ownership, stop and flip methods.
base = runpy.run_path(str(parent.parents[1]/'y700_dp/output_test.py'))
source = (dp/'Sm8750DpOut.cpp').read_text()
stubs = base['STUBS']
a = stubs.index('extern "C" int y700_dp_current()')
b = stubs.index('static uint64_t now;', a)
stubs = stubs[:a] + stubs[b:] + '#include "Transport.h"\n#include "Lab.h"\n'
body = source[source.index('namespace sm8750dpout {'):]
mmio = base['MMIO'].replace('assert(secondary ||', '''if (off>=0x82000 && off<0x83000) {
        assert(lab.grant);
        ++lab.dceWrites;
        if (lab.failDce==off) { lab.failDce=0; return; }
    }
    assert((off>=0x82000 && off<0x83000) || secondary ||''')
body = body[:body.index('__attribute__((noinline)) uint32_t mmioRd')] + mmio + body[body.index('#include "Encoder.inc"'):]
body = body.replace('__asm__ volatile("dsb sy" ::: "memory");', '(void)0;')
body = body.replace('IOMemoryMap *gMap = nullptr;', '[[maybe_unused]] IOMemoryMap *gMap = nullptr;')
(out/'output.cpp').write_text(stubs + body + '\n#include "DpuLab.inc"\n')
