#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Exercise the actual report routines, not a reimplementation of their formatting."""
import os
from pathlib import Path
import shutil
import subprocess
from unittest.mock import patch
from prepare import (HERE, UPSTREAM, SERIES, PATCH, ORIGINAL, KERNEL, E_KERNEL, RECORDS,
                     derive, digest, require, stage_after_reference, I3_INPUTS, sha256)

PM = 'osfmk/arm64/sm8750_pm.c'
RPMH = 'osfmk/arm64/sm8750_rpmh.h'


def restore(tmp):
    root = tmp / 'downstream'
    derive(root)
    series = root / SERIES
    names = [s.strip() for s in (series / 'series').read_text().splitlines()
             if s.strip() and not s.startswith('#')]
    assert names[-1] == 'local/' + PATCH.name
    files = (PM, RPMH)
    for name in names[:-1]:
        path = series / name
        if any(('+++ b/' + f).encode() in path.read_bytes() for f in files):
            subprocess.run(['git', 'apply', '--whitespace=nowarn', *('--include=' + f for f in files), path],
                           cwd=tmp, check=True)
    pm, rpmh = tmp / PM, tmp / RPMH
    assert digest(pm) == '5784f369912cf2cd26d9598f9e8a2faafc9735b36c434a7e3ee3da14595b0773'
    assert digest(rpmh) == 'c5991cd9655eca6f9ef1065661767f1c0641c8574487a6ee989cf078641002d8'
    old = pm.read_text()
    with (series / names[-1]).open('rb') as f:
        subprocess.run(['git', 'mailinfo', 'msg', 'diff'], cwd=tmp, stdin=f, check=True,
                       stdout=subprocess.DEVNULL)
    raw = (tmp / 'diff').read_bytes().split(b'\n', 1)[1]
    cast = b'snprintf(buf + n, len - (size_t)n,'
    assert raw.count(cast) == 1
    source = raw.replace(cast, b'snprintf(buf + n, len - n,')
    assert sha256(source).hexdigest() == 'adfacd447fba8ff760052d6069ce2188392e06dd4a728895331c9952a7a098c6'
    for opts in ([], ['--reverse']):
        subprocess.run(['git', 'apply', '--whitespace=error', *opts, 'diff'], cwd=tmp, check=True)
        if not opts:
            new = pm.read_text()
    assert pm.read_text() == old and old != new
    print('PASS restored PM/RPMh, mailinfo, I3 diff + one checked cast, apply/reverse, series', len(names))

    def between(s, a, b):
        start = s.index(a)
        return s[start:s.index(b, start)]
    def function(s, signature):
        start = s.index(signature)
        return s[start:s.index('\n}', start) + 3]

    (tmp / 'ddr.inc').write_text(between(rpmh.read_text(), '#define SM8750_DDR_STATS_OFF',
                                          'static inline void\nsm8750_ddr_stats_format_delta'))
    (tmp / 'state.inc').write_text(between(new, '#define SM8750_IDLE_LEVELS', 'bool sm8750_cpuidle_on'))
    fmt = 'size_t\nsm8750_cpuidle_format('
    (tmp / 'report.inc').write_text(
        between(new, 'static uint64_t\nsm8750_rd64', '/*\n * SMEM subsystem sleep stats')
        + function(new, 'static size_t\nsm8750_llcc_line')
        + function(new, 'static size_t\nsm8750_cpuidle_line')
        + between(new, 'static size_t\ny700_idle_append', fmt)
        + function(new, fmt))
    (tmp / 'baseline.inc').write_text(function(old, fmt))


def guards(tmp):
    if not ORIGINAL.is_file():
        print('SKIP local kernel checks (private E input absent)')
        return
    work = tmp / 'private'
    kernel = work / KERNEL
    kernel.parent.mkdir(parents=True)
    shutil.copyfile(ORIGINAL, kernel)
    assert digest(kernel) == E_KERNEL and all(r not in kernel.read_bytes() for r in RECORDS)
    source = tmp / 'candidate' / KERNEL
    source.parent.mkdir(parents=True)

    def reject(w, base, message):
        try:
            stage_after_reference(w, base)
        except ValueError as e:
            require(message in str(e), str(e))
            return
        raise AssertionError('did not reject ' + message)

    with patch.dict(os.environ, {}, clear=True):
        assert not stage_after_reference(work, b'')
        reject(HERE.parents[1] / 'work', b'', 'private kernel copy')
        os.environ['Y700_I3_BUILD'] = str(tmp / 'candidate')
        reject(work, b'', 'need Y700_I3_BUILD')
        os.environ['Y700_I3_SHA256'] = E_KERNEL
        reject(work, b'', 'reference KC')
        # The optional private KC fixture is extracted from the same E BOOT input as build.py.
        boot = HERE.parents[1] / 'settings/candidate/E-dual-settings.BOOT.BIN'
        if boot.is_file():
            import sys
            sys.path.insert(0, str(UPSTREAM / 'image'))
            from trust_gate import payload
            kc = payload(boot)[0]
            ref = work / 'kernelcollection-persistent.bin'
            ref.write_bytes(b'corrupt')
            reject(work, kc, 'reference KC')
            ref.write_bytes(kc)
            stamp = source.with_name('kernel.inputs.sha256')
            stamp.write_text('invalid')
            reject(work, kc, 'build inputs')
            stamp.write_text(I3_INPUTS)
            source.write_bytes(b'not a kernel')
            reject(work, kc, 'unapproved kernel')
            os.environ['Y700_I3_SHA256'] = digest(source)
            reject(work, kc, 'MH_EXECUTE')
            shutil.copyfile(ORIGINAL, source)
            os.environ['Y700_I3_SHA256'] = E_KERNEL
            reject(work, kc, 'missing kernel marker')
            assert ref.read_bytes() == kc
            print('PASS private E KC, stale inputs, digest, architecture and missing markers rejected')
        else:
            print('SKIP private E BOOT checks')
    assert digest(kernel) == digest(ORIGINAL) == E_KERNEL
    print('PASS original kernel retained, partial opt-in and in-place mutation rejected')


if __name__ == '__main__':
    import sys
    if not __debug__:
        raise RuntimeError('enable assertions')
    work = Path(sys.argv[1]).resolve()
    restore(work)
    guards(work)
