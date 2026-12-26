# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Replay a charger restart inside the staged QRTR reader and writer."""
from pathlib import Path
import subprocess as sp
import tempfile
from display import HERE, once
import dock_domain


def test(w):
    raw = dock_domain.SOURCE.read_text()
    s = dock_domain.source(raw)
    try:
        dock_domain.source(raw+' ')
    except ValueError:
        pass
    else:
        raise AssertionError('unreviewed QRTR source')
    assert 'gPdUps' not in s and 'gPdState' not in s
    assert s.count('if (sm8750_qrtr_charger_pd(NULL)) pdState(0,') == 2
    assert s.count('if (domain_changed) erhai_adsp_charger_domain(domain_state, domain_generation);') == 1
    state = s[s.index('static uint64_t gChargerSnapshot;'):s.index('extern void erhai_adsp_charger_domain')]
    writer = s[s.index('static void pdState('):s.index('/* The ADSP',s.index('static void pdState('))]
    reader = s[s.index('uint32_t sm8750_qrtr_charger_pd('):]
    start = s.index('    const uint8_t domain_changed = gChargerChanged;')
    delivery = s[start:s.index('    for (unsigned i = 0; i < n;',start)]
    assert delivery.index('sm8750_qrtr_charger_pd(') < delivery.index('IOLockUnlock(lock);')
    store = '__atomic_store_n(&gChargerSnapshot, next, __ATOMIC_RELEASE);'
    writer = once(writer, store, 'beforePublish();\n    '+store+'\n    afterPublish();')
    load = '__atomic_load_n(&gChargerSnapshot, __ATOMIC_ACQUIRE);'
    reader = once(reader, load, load+'\n    afterRead();')
    (w/'domain.inc').write_text(state+reader+writer+'static void deliver(int lock) {\n'+delivery+'}\n')
    for sanitizer in ('address,undefined','thread'):
        sp.run(['/usr/bin/clang++','-std=c++17','-O1','-Wall','-Wextra','-Werror',
                '-fsanitize='+sanitizer,'-fno-sanitize-recover=all','-I',w,'-I',dock_domain.SOURCE.parent,
                HERE/'test_dock_domain.cpp','-o',w/'domain'],check=True)
        sp.run([w/'domain'],check=True,timeout=30)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as t:
        test(Path(t))
