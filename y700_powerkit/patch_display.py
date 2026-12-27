# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Y700-only changes to the disposable DPU sources."""
from pathlib import Path

HERE = Path(__file__).resolve().parent


def once(s, before, after):
    if s.count(before) != 1:
        raise ValueError('DPU input changed: ' + before)
    return s.replace(before, after)


def scanout(src):
    # The I window was chosen for >=90 Hz. A full 60 Hz frame needs 16.67 ms.
    src = once(src, 'kConfirmWindowUs = 12000u', 'kConfirmWindowUs = 20000u')
    # Preserve sampleIntf and the upstream probe and rate helpers.
    begin = src.index('inline bool engineStill(')
    sampler = src.index('template <class Rd>\ninline IntfSample sampleIntf', begin)
    stop = src.index('template <class Rd, class Wr, class DelayUs>\ninline Outcome stop', sampler)
    end = src.index('struct IntfRate', stop)
    src = src[:begin] + src[sampler:stop] + (HERE/'ScanoutTransition.inc').read_text() + src[end:]
    return src


def capture(s):
    # A disconnected link can return all ones. Bit tests alone would take
    # that as an enabled DSI host, powered PHY and locked PLL.
    s = once(s, 'if ((s.dsiWord(l, kDsiCtrl) &',
             'if (s.dsiWord(l, kDsiCtrl) == ~0u || (s.dsiWord(l, kDsiCtrl) &')
    s = once(s, 'p.pllRead = (phyWord(p, kPhyCtrl0)',
             'p.pllRead = phyWord(p, kPhyCtrl0) != ~0u && (phyWord(p, kPhyCtrl0)')
    s = once(s, 'if (!(pllWord(s.phy[0], kPllStatusOne) &',
             'if (pllWord(s.phy[0], kPllStatusOne) == ~0u || !(pllWord(s.phy[0], kPllStatusOne) &')
    s = once(s, '    s.gdscr = io.rd(kDispCc + kCcMdssGdsc);', '''
    s.gdscr = io.rd(kDispCc + kCcMdssGdsc);
    if (s.gdscr == ~0u || !(s.gdscr & 0x80000000u))
      return *why = "MDSS power lost during capture", false;''')
    s = once(s, '  if (depth >= kLink) {\n    for (unsigned l', '''  for (unsigned l = 0; l < 2; ++l)
    if (s.dsiWord(l,kDsiTotal) == ~0u || s.dsiWord(l,kDsiActiveH) == ~0u || s.dsiWord(l,kDsiActiveV) == ~0u)
      return *why = "DSI timing unreadable", false;
  if (depth >= kLink) {
    for (unsigned l''')
    s = once(s, 'if (!pllRunning(s.ccMode[p], s.ccOpmode[p]))',
             'if (s.ccMode[p] == ~0u || s.ccOpmode[p] == ~0u || !pllRunning(s.ccMode[p], s.ccOpmode[p]))')
    return feedback(s)


def feedback(s):
    # Only reserved-bit control/status words have the all-ones sentinel.
    # Arbitrary data words (including counters) may legally be all ones.
    s = once(s, 'struct Report {', 'struct Report {\n  bool busLost = false;')
    s = once(s, '    ++r.stores;', '    if (r.busLost) return;\n    ++r.stores;')
    s = once(s, '  void set(uint64_t pa, uint32_t bits) { wr(pa, io.rd(pa) | bits); }',
             '''  uint32_t control(uint64_t pa) {
    if (r.busLost) return ~0u;
    const uint32_t v = io.rd(pa);
    if (v == ~0u) {
      r.busLost = true;
      fail("display control bus unavailable");
    }
    return v;
  }
  void set(uint64_t pa, uint32_t bits) { wr(pa, control(pa) | bits); }''')
    s = once(s, 'wr(pa, io.rd(pa) & ~bits);', 'wr(pa, control(pa) & ~bits);')
    s = once(s, 'if ((io.rd(pa) & mask) == want) return true;', '''const uint32_t value = control(pa);
      if (!r.ok) return false;
      if ((value & mask) == want) return true;''')
    s = once(s, 'if (pllRunning(io.rd(b + kPllMode), io.rd(b + kPllOpmode))) return true;',
             '''const uint32_t mode = control(b + kPllMode), op = control(b + kPllOpmode);
    if (!r.ok) return false;
    if (pllRunning(mode, op)) return true;''')
    s = once(s, 'if (io.rd(b + kPllMode) & kPllPcalNotDone)', 'if (control(b + kPllMode) & kPllPcalNotDone)')
    s = once(s, 'if (io.rd(g) & kGdscHwCtrl)', 'if (control(g) & kGdscHwCtrl)')
    s = once(s, '(io.rd(kDsiPhy[1] + kPhyClkCfg1) &', '(control(kDsiPhy[1] + kPhyClkCfg1) &')
    s = once(s, 'const uint32_t ctrl = io.rd(d + kDsiCtrl), clk = io.rd(d + kDsiClkCtrl);',
             '''const uint32_t ctrl = control(d + kDsiCtrl), clk = control(d + kDsiClkCtrl);
      if (r.busLost) return;''')
    s = once(s, '    panel::Packet p;', '    if (r.busLost) return false;\n    panel::Packet p;')
    s = once(s, '      resetHosts();\n      for (unsigned l', '''      resetHosts();
      if (r.busLost) return false;
      for (unsigned l''')
    s = once(s, '    resetHosts();\n    checkHosts();', '    resetHosts();\n    if (!r.ok) return false;\n    checkHosts();')
    # Read back only stable video fields, never status, FIFO or shadow triggers.
    s = once(s, 'wr(kDsi[l] + kDsiCtrl, s.dsiWord(l, kDsiCtrl));',
             '''wr(kDsi[l] + kDsiCtrl, s.dsiWord(l, kDsiCtrl));
    at("DSI video readback");
    constexpr uint32_t fields[] = {kDsiCtrl, kDsiActiveH, kDsiActiveV, kDsiTotal};
    for (unsigned l = 0; l < 2; ++l) {
      for (uint32_t off : fields) {
        const uint32_t mask = off == kDsiCtrl ? panel::kCtrlRun : ~0u;
        if (!poll(kDsi[l]+off,mask,s.dsiWord(l,off)&mask,5,200,"DSI video restore unconfirmed")) return;
      }
    }''')
    s = once(s, 'void interruptsOn(Io &io, const Snapshot &s)', 'bool interruptsOn(Io &io, const Snapshot &s)')
    return once(s, '''  if (!s.valid || s.depth < kMdssDepth) return;
  io.wr(kMdp + kTopIntr2En, s.intr2En);
  io.wr(kMdp + kTopIntrEn, s.intrEn);''', '''  if (!s.valid || s.depth < kMdssDepth) return s.valid;
  if (!io.wr(kMdp + kTopIntr2En, s.intr2En) || !io.wr(kMdp + kTopIntrEn, s.intrEn)) return false;
  return io.rd(kMdp + kTopIntr2En) == s.intr2En && io.rd(kMdp + kTopIntrEn) == s.intrEn;''')


def slices(s):
    s = once(s, '  const sleep_scanout::GateRegs gate{gcc[sleep_scanout::kGccDispAhbOff >> 2], cc[sleep_scanout::kDispccGdscOff >> 2],',
             '''  const uint32_t ahb = gcc[sleep_scanout::kGccDispAhbOff >> 2];
  if (!sleep_scanout::branchUsable(ahb)) {
    if (why) *why = "gcc-disp-ahb";
    return false;
  }
  const sleep_scanout::GateRegs gate{ahb, cc[sleep_scanout::kDispccGdscOff >> 2],''')
    s = once(s, 'bool gSleepOn;', '''bool gSleepOn;
uint32_t y7State;
y700::Cycle y7Cycle;''')
    s = once(s, 'void sleepScanoutInit(IOService *dpu)', '''void publishY700Ready(IOService *dpu) {
  const unsigned depth = __atomic_load_n(&gColdDepth, __ATOMIC_RELAXED);
  dpu->setProperty("Y700ColdPanelDepth", depth, 32);
  dpu->setProperty("Y700ColdPanelReady", !gColdFailed && depth == cold::kMdssDepth && gSleepIntf &&
                   gSleepGcc && gSleepDispcc ? kOSBooleanTrue : kOSBooleanFalse);
}
void sleepScanoutInit(IOService *dpu)''')
    s = once(s, 'if (gSleepOn) coldInit();', '''PE_parse_boot_argn("sm8750-sleep-state", &y7State, sizeof y7State);
  if (gSleepOn) coldInit();
  dpu->setProperty("Y700SleepState", y7State, 32);
  publishY700Ready(dpu);''')
    s = once(s, 'sleepScanoutPreSleep(); *result = kIOReturnSuccess; return true;', '''sleepScanoutPreSleep();
    if (y7Cycle.cancel(y7State, gSleepState, gColdOff, gColdSnap ? gColdSnap->depth : 0, gColdFailed)) {
      const IOReturn rc = sm8750power::cancelSystemSleep("Sm8750Dpu", "Y700 panel not quiescent");
      ++y7Cycle.cancellations;
      if (rc != kIOReturnSuccess) ++y7Cycle.refused;
      note("Y700 DPU: sleep cancellation rc=%#x", rc);
    }
    *result = kIOReturnSuccess; return true;''')
    s = once(s, 'if (!gSleepOn || !gSleepSvc) return;', '''if (!gSleepOn || !gSleepSvc || y7Cycle.unsafe || gSleepState.stopped) return;''')
    s = once(s, '  const bool open = sleepClockOpen(&why);', '''  const bool open = sleepClockOpen(&why);
  if (!open || !flipTransactionLock()) return;
  y7Cycle.pause(true);''')
    s = once(s, 'if (!out.ok) flipPanelEnd(false);', '''if (!out.ok) {
    if (out.unsafe) {
      y7Cycle.undo(false);
      gColdDepth = 0;
      gColdFailed = true;
    }
    flipPanelEnd(out.unsafe);
    y7Cycle.pause(out.unsafe);
  }''')
    s = once(s, 'if (out.ok) coldSleep(gSleepState.seq);',
             'if (out.ok && y7Cycle.dualStop(gSleepState)) coldSleep(gSleepState.seq);')
    s = once(s, '  if (!off.ok) {\n    const cold::Report undo', '''  if (off.busLost) {
    // An inaccessible domain cannot safely run an ordinary timeout undo.
    gColdDepth = 0;
    gColdFailed = true;
    y7Cycle.undo(false);
    note("cold #%u: no display access at %s, holding flips", seq, off.step);
    return;
  }
  if (!off.ok) {
    const cold::Report undo''')
    s = once(s, '    note("cold #%u: off FAILED',
             '    y7Cycle.undo(undo.ok, off.reached == cold::kMdssDepth);\n    note("cold #%u: off FAILED')
    s = once(s, 'gColdFailed = true;\n    }\n  }\n  const char *why = "";',
             'gColdFailed = true;\n      return false;\n    }\n  }\n  const char *why = "";')
    s = once(s, 'if (!gColdConfigured) return true;   // as without the cold path',
             'if (!gColdConfigured) return sleepClockOpen(nullptr);')
    # Sample within the same transaction lock as a mode switch. Release it
    # during the 200ms interval so the sleep action is never waiting for a timer.
    s = once(s, '  const auto m = sleep_scanout::measureRateGate(rd, [](uint32_t ms) { IOSleep(ms); }, nowUs, sleepClockOpen, 200u);',
             '''  IOLock *lock = flipTransactionLock();
  if (!lock) return;
  const auto gate = [](const char **why) { return !y7Cycle.paused() && sleepClockOpen(why); };
  const auto wait = [lock](uint32_t ms) { IOLockUnlock(lock); IOSleep(ms); IOLockLock(lock); };
  IOLockLock(lock);
  const auto m = sleep_scanout::measureRateGate(rd, wait, nowUs, gate, 200u);
  IOLockUnlock(lock);''')
    begin = s.index('void sleepScanoutPostResume()')
    end = s.index('void dpuSlicesStart(', begin)
    return s[:begin] + (HERE/'Resume.inc').read_text() + '''}  // namespace

extern "C" bool y700_scanout_blocked() { return y7Cycle.paused(); }

''' + s[end:]


def refresh(s):
    s = once(s, 'void IOLockLock(void *lock);', 'void IOLockLock(void *lock);\nbool y700_scanout_blocked();')
    s = once(s, '    if (!ensureMapped()) {', '''    if (y700_scanout_blocked()) {
        IOLockUnlock(lock);
        return kIOReturnNotReady;
    }
    if (!ensureMapped()) {''')
    s = once(s, 'if (!(gdsc & 0x80000000u))', 'if (gdsc == 0xffffffffu || !(gdsc & 0x80000000u))')
    return once(s, 'if (!(en0 & 1u)', '''if (en0 == ~0u || en1 == ~0u || dsi0Ctrl == ~0u || dsi1Ctrl == ~0u ||
        !(en0 & 1u)''')


def compose_color(out, dpu, source):
    """Apply location 9 directly, keeping each DSPP's own boot PCC and the existing brightness path."""
    # Origin: yzddmr6/onepluspad-2pro-macos dbd03ea0 and 119e52ff.
    header = (dpu/'DpuNightShift.h').read_text()
    start = header.index('// This opt-in path')
    header = once(header, header[start:header.index('#pragma once', start)],
                  '// Location 9 is already composed. Exact identity restores the captured panel PCC.\n')
    start = header.index('    // Location 9 includes adaptation')
    header = once(header, header[start:header.index('    if (identityInput) correction_', start)],
                  '''    // The first sample can already be in the middle of a ramp.
    matrix_ = identityInput ? identity() : d.m;
''')
    start = header.index('  static bool invertReference(')
    header = once(header, header[start:header.index('  uint32_t correction_', start)],
                  '  Matrix matrix_ = identity();\n')
    (out/'DpuNightShift.h').write_text(header)
    # DCS panel power stays disabled on this board. The existing colour-only notification must still reach the worker.
    source = once(source, 'if (gA.panel && name->isEqualTo("Sm8750DpuPanel"))',
                  'if ((gA.panel || gA.nightShift) && name->isEqualTo("Sm8750DpuPanel"))')
    start = source.index('      note("night shift: PCC read back apply')
    end = source.index('    } else if (replay)', start)
    source = once(source, source[start:end], '''      char line[128];
      snprintf(line, sizeof line, "%05x %05x %05x | %05x %05x %05x | %05x %05x %05x / "
               "%05x %05x %05x | %05x %05x %05x | %05x %05x %05x",
               l[0][0], l[1][0], l[2][0], l[0][1], l[1][1], l[2][1], l[0][2], l[1][2], l[2][2],
               r[0][0], r[1][0], r[2][0], r[0][1], r[1][1], r[2][1], r[0][2], r[1][2], r[2][2]);
      if (gService) gService->setProperty("sm8750-dpu-night-shift-pcc", line);
      if (switching)
        note("night shift: PCC read back apply %u, %s, en %x/%x, %d us; DSPP0/1 %s",
             gPccApplies, why, a.enable[0], a.enable[1], a.latchUs, line);
''')
    return once(source, '  const bool changed = !pcc::same(wanted, gNightShiftLast);',
                '''  const bool changed = !pcc::same(wanted, gNightShiftLast);
  const bool switching = wanted.dspp[0].enabled != gNightShiftLast.dspp[0].enabled ||
                         wanted.dspp[1].enabled != gNightShiftLast.dspp[1].enabled;''')
