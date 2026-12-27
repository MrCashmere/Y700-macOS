# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026 chenyuhao0628 and contributors.
"""Keep the I firmware and release an unused TM03 core before quarantine."""
import re
import shutil
import subprocess as sp

from board_firmware import VIDEO
from display import ROOT, once, span


def stage(video):
    # b1f341c6, patch 06. No PAS call or live processor in these four
    # stages. After a detach or power error the original guards still apply.
    header = video/'VideoBringup.h'
    body = once(header.read_text(), '''    if (opt.level == 6) quarantineReason = rc;
    teardown(smmuLockHeld);''', '''    const bool prePasFwFail = stepNo >= kStepFwFile && stepNo <= kStepFwMeta &&
                              !fst.initDone && !fst.loaded && !watchdogSeen && !rep.fsr;
    if (opt.level == 6 && !prePasFwFail) quarantineReason = rc;
    teardown(smmuLockHeld);
    if (opt.level == 6 && prePasFwFail) quarantineReason = teardownRc ? teardownRc : rc;''')
    # Native capability probes run outside CoreHold. Keep the same field
    # and publish every transition, including the boot-time reservation.
    body = once(body, '  bool dmaHeld = false;', '''  bool dmaHeld = false;
  bool publishDma(bool held)
  {
    __atomic_store_n(&dmaHeld, held, __ATOMIC_RELEASE);
    return held;
  }''')
    body = once(body, '        dmaHeld = false;', '        publishDma(false);')
    header.write_text(once(body, '      dmaHeld = true;', '      publishDma(true);'))

    # In recovery, a prior session error does not make a failed STOP a DMA fence.
    session = video/'VideoSession.h'
    body = once(session.read_text(), '(!recoverCleanup || type == Close)',
                '(!recoverCleanup || type == Stop || type == Close)')
    body = span(body, '            if (recoverCleanup && stopPending == port',
                '              fail(kErrHfi, type, flags, port, p[5], b[2]);',
                '''            if (stopPending != port || !port || !(flags & kHfiFwSuccess) || (flags & kHfiFwSessionError))
''')
    session.write_text(body)

    core = video/(VIDEO+'.cpp')
    shutil.copyfile(ROOT/'y700_touch_dma/Kernel.h', video/'VpuKernel.h')
    src = once(core.read_text(), '#include <libkern/crypto/sha2.h>', '#include "VpuKernel.h"')
    src = once(src, '(gBringup.dmaHeld = gHw.dmaAllocCore(gBringup.dma))',
               'gBringup.publishDma(gHw.dmaAllocCore(gBringup.dma))')
    src = once(src, 'gCoreLock && gBringup.dmaHeld;',
               'gCoreLock && __atomic_load_n(&gBringup.dmaHeld, __ATOMIC_ACQUIRE);')
    # A failed native close retains its owner and budget even when the
    # pre-PAS failure has already released the core DMA.
    src = once(src, 'Boot backing stays wired in both cases. Only quarantine poisons the entry.',
               'Keep the quarantined owner out of the free session slots.')
    close = 'gSessions.closed(sid, rc && held);'
    reader = 'bootArg("sm8750-video-vt", 0)'
    if src.count(close) != 2 or src.count(reader) != 2:
        raise ValueError('unexpected native video consumers')
    src = src.replace(close, 'gSessions.closed(sid, rc && (held || core.quarantineReason));')
    # The retained VTParavirt object was shortened by the I build.
    core.write_text(src.replace(reader, 'bootArg("yvv", 0)'))


def check_object(core, old):
    from energy import abi
    if 'arm64e' not in sp.check_output(['file', core], text=True) or abi(core) != abi(old):
        raise ValueError('VPU exports or authenticated targets changed')
    for obj in (old, core, old.with_name(VIDEO+'VTParavirt.o')):
        fields = obj.read_bytes().split(b'\0')[:-1]
        imports = sp.check_output(['llvm-nm', '-uj', obj], text=True).split()
        if fields.count(b'yvv') != 1 or b'sm8750-video-vt' in fields or '_PE_parse_boot_argn' not in imports:
            raise ValueError('VPU boot argument mismatch in '+obj.name)


def signature(obj):
    """Match every instruction of v3fail except words rewritten by the KC linker."""
    listing = sp.check_output(['llvm-objdump', '-dr', obj], text=True)
    symbol = '__ZN11sm8750video7BringupIN12_GLOBAL__N_18KernelHwEE6v3failEiib'
    body, = [part for part in re.split(r'(?m)^[0-9a-f]+ <', listing) if part.startswith(symbol+'>:')]
    insns = [(int(pc, 16), int(word, 16).to_bytes(4, 'little'))
             for pc, word in re.findall(r'(?m)^\s*(\w+):\s+([0-9a-f]{8})\s+', body)]
    patched = {int(pc, 16) for pc in re.findall(r'(?m)^\s*(\w+):\s+ARM64_RELOC_', body)}
    if (not insns or not patched or not patched < {pc for pc, _ in insns}
            or any(pc != insns[0][0]+4*i for i, (pc, _) in enumerate(insns))
            or '8teardownEb' not in body):
        raise ValueError('incomplete VPU failure function')
    return re.compile(b''.join(b'.{4}' if pc in patched else re.escape(word) for pc, word in insns), re.DOTALL)


def check_link(code, pattern, targets):
    matches = list(pattern.finditer(code))
    if len(matches) != 1 or matches[0].start() % 4 or matches[0].start() not in targets:
        raise ValueError('wrong VPU failure path in linked video module')
