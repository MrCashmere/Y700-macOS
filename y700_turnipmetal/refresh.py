# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Adapt miaoyu114514-coder/Y700-macOS 29b27ce (gop.cpp and dpu_refresh.cpp)
to the source-built TB322FC panel and its Display I3 idle policy."""
import json
import runpy
import os
import struct
import tomllib
import subprocess as sp
from display import ROOT, HERE, board_header, once, span
from y700_ci import elden

REFRESH = ROOT/'y700_refresh'


def panel_flags():
    if not os.environ.get('Y700_TM03_PANEL_144'):
        return ()
    if not os.environ.get('Y700_TM03'):
        raise ValueError('144 Hz is a TM03-only panel candidate')
    return ('-DY700_TM03_PANEL_144',)


def verify_table(data, module):
    # Readback can run without a build tree. Decode the board independently
    # of the generated C++ header, retaining the original I control signature.
    control = struct.pack('<24I', 120,1000,1000,26,330,138, 60,1001,990,3426,330,138,
                          90,1002,995,26,50,330, 165,1003,998,26,50,50)
    candidate = panel_flags()
    if candidate:
        board = tomllib.loads(elden.read('boards/elden/board.toml').decode())
        modes = board['display']['panel']['modes']
        if [m['hz'] for m in modes] != [120,165,144,90,60]:
            raise ValueError('unexpected elden timing order')
        expected = b''.join(struct.pack('<6I', m['hz'], 1000+i, 1000+len(modes)-i,
                                        m['vertical'][0], m['vertical'][2], m['horizontal_per_link'][0])
                            for i, m in enumerate(modes))
        other = control[:12]
    else:
        expected = control
        other = struct.pack('<3I', 120,1000,1005)
    if data.count(expected) != 1 or data.count(expected[:12]) != 1 or other in data:
        raise ValueError(f'{module}: missing, mixed or ambiguous refresh table')
    start = data.index(expected)
    end = start+len(expected)
    if not candidate and (data.startswith(struct.pack('<I',144), end) or
                          data.startswith(struct.pack('<I',1004), end+4)):
        raise ValueError(f'{module}: unexpected fifth timing')
    # Check both sides of the 1000..1004 ID range, even for a corrupt Hz.
    for pos in (start-24, end):
        if 0 <= pos <= len(data)-8:
            timing_id, = struct.unpack_from('<I', data, pos+4)
            if 999 <= timing_id <= 1005:
                raise ValueError(f'{module}: extra adjacent timing')


def verify_mode_block(gop, timings):
    # Slots in the desktop IOMFB ABI, relative to the existing mode setter.
    slots = {
        '__ZN16NativeGopDisplay20set_digital_out_modeEjj': 291,
        '__ZNK16NativeGopDisplay9get_blockEP4taskjjPKyjPhm': 333,
        '__ZN16NativeGopDisplay14get_block_sizeEP4taskjPj': 339,
    }
    relocs = sp.check_output(['otool', '-rv', gop], text=True).splitlines()
    origins = []
    for symbol, slot in slots.items():
        row, = [r for r in relocs if ' AUTH ' in r and r.split()[-1] == symbol]
        origins.append(int(row.split()[0], 16) - slot*8)
    name = '_y700_active_timing'
    exports = sp.check_output(['llvm-nm', '-gj', '--defined-only', timings], text=True).split()
    if len(set(origins)) != 1 or name not in exports or not any(
            ' BR26 ' in r and r.split()[-1] == name for r in relocs):
        raise ValueError('GOP mode query slots or timing lookup missing')


def panel_modes(s):
    # Use the I layout verified by display.py, not the v0.15 object offsets.
    s = span(s, '// Hook 1:', '// Hook 2:', '''static uint32_t panelHz(const void *self) {
    return __atomic_load_n(&cfield<uint32_t>(self, kOffRefreshHz), __ATOMIC_ACQUIRE);
}

extern "C" uint32_t y700_active_timing(const void *self) {
    const auto *mode = y700refresh::findByHz(panelHz(self));
    return mode ? mode->timingId : 0;
}

// The caller owns the array and releases it on any partial failure.
extern "C" uint32_t y700_setup_timings(void *timings, void *colors, const void *self) {
    const auto width = cfield<uint64_t>(self, kOffVideoWidth);
    const auto height = cfield<uint64_t>(self, kOffVideoHeight);
    const auto *active = y700refresh::findByHz(panelHz(self));
    if (width != y700refresh::kPanelWidth || height != y700refresh::kPanelHeight ||
        !active || !appendExtraTiming(timings, colors, width, height, *active)) return 0;
    for (const auto &mode : y700refresh::kModes)
        if (mode.hz != active->hz && !appendExtraTiming(timings, colors, width, height, mode)) return 0;
    return active->timingId;
}

''')
    s = once(s, 'uint32_t curHz = cfield<uint32_t>(self, kOffRefreshHz);', 'uint32_t curHz = panelHz(self);')
    s = once(s, 'const uint32_t curHz = field<uint32_t>(self, kOffRefreshHz);',
             'const uint32_t curHz = panelHz(self);')
    s = once(s, '        field<uint32_t>(self, kOffRefreshHz) = m->hz;\n', '')
    s = once(s, '        field<uint64_t>(self, kOffLastVsyncNotifyAbs) = 0;', '''        field<uint64_t>(self, kOffLastVsyncNotifyAbs) = 0;
        __atomic_store_n(&field<uint32_t>(self, kOffRefreshHz), m->hz, __ATOMIC_RELEASE);''')
    s = once(s, 'curHz < 30u || curHz > 240u', '!y700refresh::findByHz(curHz)')
    s = once(s, '    if (m->hz != curHz) {', '''    // One built-in display, serialized by its work-loop gate. After an
    // uncertain switch even the old reported mode needs a new transaction.
    static bool retry = false;
    if (m->hz != curHz || retry) {''')
    s = once(s, '        if (dr != kIOReturnSuccess) {', '''        retry = dr != kIOReturnSuccess;
        if (retry) {''')
    return once(s, 'if (!ioRegSetPropNum(self, "DPTimingModeId", timingID, 32u))',
                '''if (!ioRegSetPropNum(self, "DPTimingModeId", timingID, 32u) ||
        !ioRegSetPropNum(self, "Y700ActiveRefreshHz", m->hz, 32u))''')


def switch(s):
    s = span(s, '#ifdef Y700_REFRESH_HOST_TEST', '#else', '''#ifdef Y700_REFRESH_HOST_TEST
uint32_t rd32(uintptr_t);
void wr32(uintptr_t, uint32_t);
inline void dsb() {}
''')
    s = span(s, '    auto matches =', '        publishRate(hz);', '''    if (!timingUnconfirmed && timingMatches(*m)) {
''')
    s = once(s, 'IOReturn applyRefreshHz(uint32_t hz) {', '''// Protected by dpuFlipTransactionLock. Keep the last published rate
// for the idle policy even while the timing shadow is unconfirmed.
bool timingUnconfirmed = false;
bool timingMatches(const y700refresh::HardwareMode &m) {
    for (unsigned i = 0; i < 2; ++i)
        if (rd32(gRegs.intf[i]+kIntfVsyncPeriod) != m.intfVsyncPeriod() ||
            rd32(gRegs.intf[i]+kIntfHsyncCtl) != m.intfHsyncCtl() ||
            rd32(gRegs.dsi[i]+kDsiTotal) != m.dsiTotal()) return false;
    return true;
}

IOReturn applyRefreshHz(uint32_t hz) {''')
    s = once(s, '    const uint32_t dsiActV = m->dsiActiveV();', '''    timingUnconfirmed = true;
    const uint32_t dsiActV = m->dsiActiveV();''')
    return once(s, 'latched && frameAfter != frameBefore && matches(0) && matches(1);',
                '''latched && frameAfter != frameBefore && timingMatches(*m);
    timingUnconfirmed = !confirmed;''')


def confirm_dual(s):
    s = span(s, 'bool timingMatches(', 'IOReturn applyRefreshHz(',
             (HERE/'RefreshCheck.inc').read_text() + '\n')
    s = span(s, '    const uint32_t gdsc = rd32(gRegs.gdsc);', '    const uint64_t t0 = nowUs();',
             '''    uint32_t intfConfig[2], countMode = ~0u;
    if (!refreshActive(intfConfig,countMode) || !liveCounters(intfConfig,countMode)) {
        IOLog("Y700RefreshDPU: inactive links or unverified counters (%x) at %u Hz\\n", countMode,hz);
        IOLockUnlock(lock);
        return kIOReturnNotReady;
    }
''')
    s = once(s, '    if (!timingUnconfirmed && timingMatches(*m)) {',
             '''    const auto timing = timingUnconfirmed ? TimingCheck::different : checkTiming(*m);
    if (timing == TimingCheck::unreadable) {
        IOLockUnlock(lock);
        return kIOReturnNotReady;
    }
    if (timing == TimingCheck::matched) {''')
    # Snapshot both controls at the post-vote gate. A new read in the
    # programming loop would come after DSI shadow writes on both links.
    s = once(s, 'const uint32_t cfg = rd32(intf + kIntfConfig);', 'const uint32_t cfg = intfConfig[i];')
    s = span(s, '    // 2. Wait for a safe active-scanout window', '    const uint32_t dsiActV =',
             '''    // Wait up to 20 ms for both interfaces to be in active scanout.
    uint32_t curLine = 0;
    unsigned tries = 0;
    while (tries < 400 && !activeWindow(curLine)) {
        ++tries;
        IODelay(50);
    }
    // The DP worker can hold the bandwidth lock across an RPMh settlement.
    // Recheck both links, CTL and scan lines before the first timing write.
    if (tries == 400 || !y700_bw_mode(m->vtotal(), hz, false)) {
        IOLog("Y700RefreshDPU: no active window or bandwidth (tries %u) at %u Hz\\n", tries,hz);
        IOLockUnlock(lock);
        return kIOReturnNotReady;
    }
    if (!refreshActive(intfConfig,countMode) || rd32(gRegs.ctl0+kCtlFlush) || !activeWindow(curLine)) {
        IOLog("Y700RefreshDPU: post-vote gate closed at %u Hz\\n", hz);
        y700_bw_abort_mode();
        IOLockUnlock(lock);
        return kIOReturnNotReady;
    }

    timingUnconfirmed = true;
''')
    s = once(s, '    wr32(gRegs.ctl0 + kCtlIntfFlush, kIntf12Mask);',
             '''    const uint32_t peerBefore = rd32(gRegs.intf[1] + kIntfFrameCount);
    wr32(gRegs.ctl0 + kCtlIntfFlush, kIntf12Mask);''')
    s = span(s, '    uint32_t frameAfter =', '    IODelay(500);', '''    uint32_t frameAfter = frameBefore;
    const bool advanced = latched && waitForBothFrames(frameBefore,peerBefore,frameAfter);
''')
    return once(s, 'latched && frameAfter != frameBefore && timingMatches(*m);',
                '''advanced && refreshActive(intfConfig,countMode) && checkTiming(*m) == TimingCheck::matched;
    if (!confirmed) IOLog("Y700 TM03 dual refresh unconfirmed at %u Hz\\n", hz);''')


def prepare(tmp, *, powerkit=False):
    if panel_flags():
        board_header(tmp)
    f11 = runpy.run_path(str(REFRESH/'f11.py'))
    dpu = f11['derive'](tmp)
    body = switch(dpu.read_text())
    if powerkit:
        from y700_powerkit import patch_display
        body = patch_display.refresh(body)
    if os.environ.get('Y700_TM03'):
        body = '''extern "C" bool y700_bw_mode(unsigned, unsigned, bool);
extern "C" void y700_bw_abort_mode();
''' + body
        # Display-off resets the GOP period tracker. Wake queries the live
        # subscription and a direct flip cancels all 30 refresh ticks.
        body = once(body, 'if (current && req->op == kSm8750DpuVsyncRegister && req->callback)',
                    '''if (current && (req->op == kSm8750DpuVsyncDisable ||
                        (req->op == kSm8750DpuVsyncRegister && req->callback)))''')
        body = once(body, 'void publishRate(uint32_t hz) {', '''void publishRate(uint32_t hz) {
    y700_bw_mode(y700refresh::findByHz(hz)->vtotal(), hz, true);''')
        body = confirm_dual(body)
    dpu.write_text(body)
    gop = tmp/'gop.cpp'
    gop.write_text(panel_modes((REFRESH/'gop_refresh.cpp').read_text()))
    test = tmp/'test_modes'
    sp.run(['/usr/bin/clang++', '-std=c++20', '-O1', '-Wall', '-Wextra', '-Werror',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', tmp, '-I', REFRESH,
            *(['-DY700_POWERKIT'] if powerkit else []),
            *(['-DY700_TM03'] if os.environ.get('Y700_TM03') else []),
            *panel_flags(), HERE/'test_modes.cpp', '-o', test], check=True)
    sp.run([test], check=True)


def install(tmp, build, k):
    for module, name, source in [('Sm8750Dpu', 'Y700RefreshDpu.o', 'y700_refresh/dpu_refresh.cpp'),
                                 ('NativeGopDisplay', 'Y700RefreshGop.o', 'gop.cpp')]:
        entries = json.loads((k/module/'objects.json').read_bytes())
        assert entries.count('/build/native-kexts/'+module+'/'+name) == 1
        dest = k/module/name
        assert dest.is_file()
        # The I compiler already has its own ErhaiDpuBoard.h on the -I path.
        build.board.av.cc(tmp/source, dest, ('-iquote', tmp, '-I', REFRESH, '-mgeneral-regs-only',
                                            '-fno-builtin', *panel_flags()))
        build.board.refresh_build.verify_no_indirect_calls(dest)
        verify_table(dest.read_bytes(), module)
    print('PASS active-first panel timings and dual-interface confirmation with Display I3')
