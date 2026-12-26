# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Publish charger state and generation together for the TM03 dock clients."""
import hashlib
import json
import os
from pathlib import Path
import subprocess as sp
from display import ROOT, once

SOURCE, = (ROOT/'y700-macos/drivers/soc/power').glob('*/Sm8750Qrtr.c')


def source(s):
    if hashlib.sha256(s.encode()).hexdigest() != '810b4b0be4d0038e942503083a2e32e563fc676605b60f575ee9822cf1c5b1c7':
        raise ValueError('recheck charger domain synchronization')
    s = once(s, s[s.index('gPdState:'):s.index('static uint8_t gChargerChanged;')],
             '''The DSP thread alone changes this word under the router lock.
 * A reader must never get an old generation paired with a new UP. */
static uint64_t gChargerSnapshot;
''')
    s = once(s, s[s.index('    const uint32_t was = gPdState;'):s.index('    if (state != was)')],
             '''    const uint64_t previous = __atomic_load_n(&gChargerSnapshot, __ATOMIC_RELAXED);
    const uint32_t was = (uint32_t)previous;
    uint32_t ups = (uint32_t)(previous >> 32);
    if (state == SERVREG_STATE_UP && was != SERVREG_STATE_UP) ++ups;
    const uint64_t next = ((uint64_t)ups << 32) | state;
    __atomic_store_n(&gChargerSnapshot, next, __ATOMIC_RELEASE);
''')
    s = once(s, '    const uint32_t domain_state = gPdState, domain_generation = gPdUps;',
             '''    uint32_t domain_generation;
    const uint32_t domain_state = sm8750_qrtr_charger_pd(&domain_generation);''')
    for why in ('link down', 'notifier gone'):
        s = once(s, f'if (gPdState) pdState(0, "{why}");',
                 f'if (sm8750_qrtr_charger_pd(NULL)) pdState(0, "{why}");')
    return once(s, '''    if (ups) *ups = __atomic_load_n(&gPdUps, __ATOMIC_ACQUIRE);
    return __atomic_load_n(&gPdState, __ATOMIC_ACQUIRE);''',
                '''    const uint64_t pair = __atomic_load_n(&gChargerSnapshot, __ATOMIC_ACQUIRE);
    if (ups) *ups = (uint32_t)(pair >> 32);
    return (uint32_t)pair;''')


def install(w, k):
    from additions import check_calls
    from energy import abi, out
    owner = k/'ErhaiAdsp/Sm8750Qrtr.o'
    assert k == w/'native-kexts' and owner.resolve() == owner and owner.stat().st_nlink == 1
    entries = json.loads((owner.parent/'objects.json').read_bytes())
    assert entries.count('/build/native-kexts/ErhaiAdsp/'+owner.name) == 1
    sdk = Path(os.environ.get('Y700_SDK') or out('xcrun','--show-sdk-path').strip())
    flags = ['/usr/bin/clang','-target','arm64e-apple-macosx26.0','-std=gnu11','-mkernel','-O2',
             '-ffreestanding','-ffixed-x18','-mno-red-zone','-fno-jump-tables','-mgeneral-regs-only',
             '-fno-builtin','-DIOLOCKS_INLINE','-DKERNEL','-DKERNEL_BUILD','-DKERNEL_PRIVATE',
             '-D__APPLE_API_PRIVATE','-D__APPLE_API_UNSTABLE','-D__APPLE_API_OBSOLETE','-D__APPLE_API_EVOLVING',
             '-Wall','-Wextra','-Werror','-Wno-sign-conversion','-Wno-shorten-64-to-32',
             '-I',ROOT/'y700-macos/drivers/common/include','-I',SOURCE.parent,
             '-isystem',sdk/'System/Library/Frameworks/Kernel.framework/Headers',
             '-include',ROOT/'y700_dp/KernelTarget.h']
    src = w/'DockQrtr.c'
    with src.open('x') as f:
        f.write(source(SOURCE.read_text()))
    ref, obj = w/'OriginalQrtr.o', w/'DockQrtr.o'
    for unit, target in ((SOURCE, ref), (src, obj)):
        sp.run([*flags,'-c',unit,'-o',target],check=True)
    def imports(path):
        return set(out('llvm-nm','-uj',path).split())
    # Apple Clang also clears automatic arrays. The original collection
    # already imports bzero for the other objects in this same module.
    assert imports(owner) <= imports(ref) <= imports(owner) | {'_bzero'}
    assert '/build/native-kexts/ErhaiAdsp/QcomQrtr.o' in entries
    assert '_bzero' in imports(owner.with_name('QcomQrtr.o'))
    assert imports(obj) == imports(ref)
    assert abi(obj) == abi(ref) == abi(owner)
    assert check_calls(obj) == check_calls(ref) == check_calls(owner) == {'49933', '43233'}
    obj.replace(owner)
    print('PASS coherent QRTR charger snapshot with original ABI and authenticated callbacks')
