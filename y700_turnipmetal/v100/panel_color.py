# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Pair the v1.0 encoded-space white point with the real FC two-half worker."""
from pathlib import Path
import shutil
import subprocess
import tomllib

HERE = Path(__file__).resolve().parent
PIN = tomllib.loads((HERE/'inputs.toml').read_text())['system']['commit']
DPU = 'drivers/soc/display/Sm8750Dpu/'

def prepare_color(out, legacy, system):
    from y700_powerkit import cold
    from y700_powerkit.patch_display import once
    def upstream(name):
        return subprocess.check_output(['git','-C',system,'show',PIN+':'+DPU+name], text=True)
    def section(s, start, end):
        if s.count(start) != 1 or s.count(end) != 1: raise ValueError('unrecognized pinned PCC colour section')
        return s[s.index(start):s.index(end,s.index(start))]
    # Preserve the existing FC worker, fixed two-half mask, panel-specific
    # calibration/correction and notifications. Do not import OnePlus panel routing.
    cold.prepare(out, upstream_root=legacy)
    old = (cold.DPU/'DpuPcc.h').read_text()
    new = upstream('DpuPcc.h')
    for s in (old,new):
        if not s.startswith('// SPDX-License-Identifier: BSD-2-Clause-Patent'): raise ValueError('unexpected PCC source')
    # The imported routine calls encodeGain. Demand an identical table and
    # implementation, not just the same helper name in two source revisions.
    table = 'constexpr uint32_t kEncode[257] ='
    if section(old,table,'// The matrix for the encoded space:') != section(new,table,'// A linear-light matrix for encoded values:'):
        raise ValueError('pinned colour table or interpolation changed')
    body = section(new,'// A linear-light matrix for encoded values:','// ------------------------------------------------------------------------------------------------------- the gamma table').rstrip()
    night = upstream('DpuNightShift.h')
    call = 'multiply(base, encode(matrix_), 48 * kOne)'
    if night.count(call) != 1: raise ValueError('unexpected v1.0 white-point composition order')
    p = out/'DpuNightShift.h'
    s = once(p.read_text(), 'class NightShift {', '/* Encoded-space helper: yzddmr6/onepluspad-2pro-macos '+PIN+
             ', DpuPcc.h (BSD-2-Clause-Patent; see LICENSE-colour). */\n'+body+'\n\nclass NightShift {')
    p.write_text(once(s,'multiply(base, matrix_, 48 * kOne)',call))
    (out/'LICENSE-colour').write_text(upstream('LICENSE'))
    shutil.copyfile(cold.DPU/'LICENSE',out/'LICENSE-FC')
