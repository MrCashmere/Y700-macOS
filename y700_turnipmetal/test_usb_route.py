# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Compare each wire reply and the staged USB status against the unchanged mux."""
from pathlib import Path
import subprocess as sp
import sys
import tempfile
from unittest.mock import patch
import dock_sleep
from display import HERE, ROOT, once

sys.path[:0] = [str(ROOT/'y700_dual'), str(ROOT/'y700_peripherals')]
import additions
import overlay
import power_telemetry
import test_ppm


def exercise(w):
    with patch.object(overlay, 'WORK', w), patch.object(overlay, 'POWER', w):
        overlay.prepare()
    power_telemetry.prepare(w)
    power_telemetry.direct(w)
    src = additions.dual_source(w/'Dual.c').read_text()
    begin = 'struct ColdPpm {'
    decl = 'extern "C" unsigned model_mux(void);\n'
    decl += 'static int record(Sm8750ChargeContract *,uint64_t,const uint8_t *,uint32_t);\n'
    head, body = test_ppm.dual.split(begin)
    fixture = head + decl + begin + body.replace('y700_receive(', 'record(')
    (w/'ppm.inc').write_text(once(fixture, 'auto n = sm8750_contract_next(&c, now, req);',
        'auto n = sm8750_contract_next(&c, now, req);\n        std::fwrite(req,1,n,stdout);'))
    args = ['-Wall','-Wextra','-Werror','-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all']
    for directory in (w, HERE, overlay.HERE, overlay.SRC, overlay.SRC.parent, power_telemetry.power/'protocol',
                      overlay.REPO/'drivers/common/include'):
        args += ['-I',directory]
    for report in (False, True):
        code = dock_sleep.dual_source(src, idle=True) if report else dock_sleep.dual_source(src)
        (w/'DockDual.c').write_text(code+'\nvoid model_set(unsigned ctl) { model_pin[0]=ctl; }\n')
        sp.run(['/usr/bin/clang',*args,'-std=gnu11','-DMODEL','-c',w/'DockDual.c','-o',w/'dual.o'],check=True)
        sp.run(['/usr/bin/clang++',*args,'-std=c++17','-DREPORT='+str(int(report)),
                HERE/'test_usb_route.cpp',w/'dual.o','-o',w/'route'],check=True)
        raw = sp.check_output([w/'route'],timeout=15)
        if not report:
            baseline = raw
            print('PASS control with both ports, ACKs, failures and PBM, trace bytes',len(raw))
        else:
            assert baseline and raw == baseline
            print('PASS identical wire, contract, port status and mux trace with USB reporting')


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as d:
        exercise(Path(d).resolve())
