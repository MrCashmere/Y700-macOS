# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build only the sleep slice against the TB322FC board, leaving the TM flip path intact."""
from pathlib import Path
import os
import shutil
import subprocess as sp
import sys
from y700_ci import elden
from . import patch_display
from .patch_display import once

ROOT = Path(__file__).resolve().parents[1]
COMMON = ROOT/'y700-macos/drivers/common'
DPU = ROOT/'y700-macos/drivers/soc/display/Sm8750Dpu'


def restore_scale(out, body, upstream_root=None):
    # Use the same layout and QSEED contracts as the TM03 producer.
    upstream = (upstream_root if upstream_root is not None else ROOT.parent/'turnip-upstream-015')/'drivers'
    source = upstream/'soc/display'/DPU.name
    for name in ('DpuScale.h', 'DpuScaleLut.h', 'DpuUbwc.h'):
        shutil.copyfile(source/name, out/name)
    for name in ('PanelScale.h', 'Layout.h'):
        shutil.copyfile(ROOT/'y700_turnipmetal'/name, out/name)
    shutil.copyfile(upstream/'common/include/SurfacePixels.h', out/'SurfacePixels.h')
    shutil.copyfile(patch_display.HERE/'ColdVig.inc', out/'ColdVig.inc')
    shutil.copyfile(patch_display.HERE/'ColdCursor.h', out/'ColdCursor.h')
    body = once(body, 'struct Snapshot {', 'struct Snapshot {\n  coldCursor::Saved cursorState{};')
    body = once(body, '#include "DpuSurvey.h"', '''#include "DpuSurvey.h"
#include "ColdCursor.h"
#include "DpuUbwc.h"
#include "PanelScale.h"
#include "Layout.h"''')
    body = once(body, 'inline uint32_t phyWord(', '#include "ColdVig.inc"\ninline uint32_t phyWord(')
    clocks = '    s.gccAxi = io.rd(kGcc + kGccDispHfAxi);'
    body = once(body, clocks, clocks + '''
    if ((!branchOn(s.mdp) && !branchHwGated(s.mdp)) || s.mdpLut == ~0u || s.vsync == ~0u || s.gccAxi == ~0u)
      return *why = "unusable panel clocks", false;
    for (unsigned p = 0; p < 2; ++p)
      if ((s.ccUse & (1u << p)) && (s.pll[p][0] == ~0u || s.pll[p][1] == ~0u))
        return *why = "panel PLL rate unreadable", false;''')
    capture = '    for (unsigned k = 0; k < kDpu.n; ++k) s.dpu[k] = io.rd(kMdss + kDpu.off[k]);'
    body = once(body, capture, capture + '''
    const auto saved = [&](uint64_t pa) { return vig::saved(s, pa); };
    if (!s.cursorState.capture([&](uint64_t pa) { return coldCursor::dma(pa) ? io.rd(pa) : saved(pa); }))
      return *why = "inconsistent panel cursor", false;
    if (!vig::timing(s, saved)) return *why = "inconsistent panel timing", false;
    if (!vig::matches(s, saved))
      return *why = "inconsistent panel scalers", false;
    if (saved(vig::pipe(0) + kSrcSize) != vig::native)
      for (unsigned i = 0; i < 2; ++i)
        if (io.rd(vig::pipe(i) + 0xa00) != scale::kQseed4Version)
          return *why = "panel scaler unavailable", false;''')
    # A cleared RCG update bit or a locked PLL alone cannot confirm its rate.
    body = once(body, '    clear(cmd, kRcgRootEn);', '''    clear(cmd, kRcgRootEn);
    constexpr auto rate = kRcgSrcMask | 0x1fu; // parent and half-integer divider
    if ((i == kRcgMdp || i == kRcgAhb) && ((control(cmd + 4) ^ (park ? 0u : s.rcgCfg[i])) & rate))
      return fail("unconfirmed panel clock source");''')
    body = once(body, '      if ((s.ccUse & (1u << p)) && !pllOn(p)) return false;', '''      if (s.ccUse & (1u << p)) {
        if (!pllOn(p)) return false;
        for (unsigned k = 0; k < 2; ++k)
          if (control(kDispCc + kCcPll[p] + kPllWords[k]) != s.pll[p][k])
            return fail("unconfirmed panel PLL rate");
      }''')
    axi = '    wr(kGcc + kGccDispHfAxi, s.gccAxi);'
    body = once(body, axi, axi + '''
    const auto vote = control(kGcc + kGccDispHfAxi);
    if (!r.ok || ((vote ^ s.gccAxi) & kCbcrEnable)) return fail("unconfirmed display AXI vote");''')
    flush = '      wr(b + kCtlFlush, flush);'
    body = once(body, flush, '      if (!r.ok) return false;\n' + flush + '\n      if (!r.ok) return false;')
    replay = '    for (unsigned k = kDpuUbwcWords; k < kDpu.n; ++k) wr(kMdss + kDpu.off[k], s.dpu[k]);'
    body = once(body, '  if (!io.wr(kMdp + kTopIntr2En,', '''  if (!vig::restored(s, [&](uint64_t pa, uint32_t) { return io.rd(pa); }) ||
      !s.cursorState.matches([&](uint64_t pa) { return io.rd(pa); })) return false;
  if (!io.wr(kMdp + kTopIntr2En,''')
    return once(body, replay, '''    const bool scaled = dpuWord(vig::pipe(0) + kSrcSize) != vig::native;
    const auto mdp = control(kDispCc + kCcMdp);
    if ((!branchOn(mdp) && !branchHwGated(mdp)) ||
        (scaled && !vig::running(control(kDispCc + kCcMdpLut)))) return fail("panel clocks unavailable");
    if (scaled)
      for (unsigned i = 0; i < 2; ++i)
        if (control(vig::pipe(i) + 0xa00) != scale::kQseed4Version) return fail("panel scaler unavailable");
''' + replay + '''
    const auto read = [this](uint64_t pa, uint32_t expected) {
      // All ones can be data in a raw LUT. Controls were checked on entry.
      return expected == ~0u ? io.rd(pa) : control(pa);
    };
    if (!r.ok || !vig::restored(s, read)) return fail("unconfirmed panel scaling");
    if (!s.cursorState.restore(*this)) return fail("unconfirmed panel cursor");
    if (scaled) {
      const auto b = vig::pipe(0);
      const auto *lut = scale::kSepLut[scale::lutRow(dpuWord(b+0xa10), dpuWord(b+0xa14))];
      for (unsigned i = 0; i < 2; ++i)
        for (unsigned j = 0; j < scale::kSepLutWords; ++j) {
          wr(vig::pipe(i) + 0xa00 + scale::kLutY + 4*j, lut[j]);
          if (!r.ok) return false;
        }
      for (unsigned i = 0; i < 2; ++i) {
        wr(vig::pipe(i) + scale::kLutCtrl, scale::kLutSwap);
        if (!r.ok) return false;
      }
    }''')


def prepare(out, *, upstream_root=None):
    out.mkdir()
    board = elden.panel(out)
    patch = elden.read('patches/v0.15.0-elden/02-display-dpu-backlight.patch')
    sp.run([sys.executable, '-B', DPU.parent/'dpu/board-header.py', board, out/'ErhaiDpuBoard.h'], check=True)
    shutil.copyfile(DPU/'DpuCold.h', out/'DpuCold.h')
    (out/'SleepScanout.h').write_text(patch_display.scanout((DPU.parent/'dpu/SleepScanout.h').read_text()))
    shutil.copyfile(patch_display.HERE/'ScanoutCycle.h', out/'ScanoutCycle.h')
    # chenyuhao0628/legion-y700-gen4-macos, patch 02. Stop before the refresh-rate changes.
    edits = patch.decode().split('diff --git a/drivers/soc/display/Sm8750Dpu/DpuCold.h ', 1)[1]
    edits = edits[edits.index('--- a/'):edits.index('@@ -944,')]
    sp.run(['git', 'apply', '-p5', '-'], cwd=out, input=edits, text=True, check=True)
    # Avoid placing an entire register snapshot on XNU's interrupt stack.
    header = out/'DpuCold.h'
    header.write_text(once(patch_display.capture(header.read_text()), 's = Snapshot();',
                           'static constexpr Snapshot clean{}; s = clean;'))
    if os.environ.get('Y700_TM03'):
        header.write_text(restore_scale(out, header.read_text(), upstream_root))
    if os.environ.get('Y700_TM03_PANEL_144'):
        if not os.environ.get('Y700_TM03'):
            raise ValueError('144 Hz requires TM03')
        # Preserve the five-mode build's diagnostic, checked by lab.check_panel_tables.
        header.write_text(once(header.read_text(), '"inconsistent panel timing"', '"INTF timing unreadable"'))
    s = (DPU/'DpuSlices.cpp').read_text()
    s = once(s, '#include "DpuCold.h"', '''#include "DpuCold.h"
#include "Sm8750PowerContract.h"
#include "ScanoutCycle.h"
static_assert(sm8750dpu::kPanelWidth == 1904 && sm8750dpu::kPanelHeight == 3040);
static_assert(sm8750dpu::kPanelVspGpio == 72 && sm8750dpu::kPanelVsnGpio == 73 &&
              sm8750dpu::kPanelResetGpio == 98 && sm8750dpu::kPanelOnCount == 37);''')
    s = once(s, '"sm8750-dpu-sleep-scanout"', '"ys"')
    s = once(s, 'uint32_t n = cold::kMdssDepth;', 'uint32_t n = 0;')
    s = patch_display.slices(s)
    if os.environ.get('Y700_TM03'):
        s = patch_display.compose_color(out, DPU, s)
        s = once(s, 'if (out.ok && y7Cycle.dualStop(gSleepState)) coldSleep(gSleepState.seq);',
                 '''if (out.ok && y7Cycle.dualStop(gSleepState)) {
    y700_bw_sleep(true);
    coldSleep(gSleepState.seq);
  }''')
        # MMCX is shared. Restore its ACTIVE and SLEEP requests even if
        # scanout cannot restart. Never access the display on that failure.
        s = once(s, 'bool coldWake(unsigned seq, bool *rebuilt)',
                 'bool coldWake(unsigned seq, bool *rebuilt, bool bandwidthReady)')
        s = once(s, 'if (!gColdConfigured) return sleepClockOpen(nullptr);',
                 'if (!gColdConfigured) return bandwidthReady && sleepClockOpen(nullptr);')
        s = once(s, '    gColdSleepVote = false;\n  }\n  if (gColdOff) {', '''    gColdSleepVote = false;
  }
  if (!bandwidthReady) {
    note("Y700 DPU: wake bandwidth unconfirmed after MMCX restore");
    return false;
  }
  if (gColdOff) {''')
        s = once(s, '    const bool powered = !y7Cycle.unsafe && coldWake(gSleepState.seq, &rebuilt);',
                 '''    // Only a full dual stop withdrew the panel vote.
    const bool ready = gSleepState.stoppedMask != 3 || y700_bw_sleep(false) || y700_bw_sleep(false);
    const bool powered = !y7Cycle.unsafe && coldWake(gSleepState.seq, &rebuilt, ready);''')
        s = 'extern "C" bool y700_bw_sleep(bool);\n' + s
    (out/'DpuSlices.cpp').write_text(s)


def test(out):
    prepare(out)
    flags = ['-DY700_TM03'] if os.environ.get('Y700_TM03') else []
    if os.environ.get('Y700_TM03_PANEL_144'):
        flags.append('-DY700_TM03_PANEL_144')
    # Run the actual policy, entry and wake functions with host-backed pages.
    staged = (out/'DpuSlices.cpp').read_text()
    gate = staged[staged.index('bool sleepClockOpen('):staged.index('void sleepProbeEnqueue(')]
    start = staged.index('void sleepScanoutPreSleep()')
    actions = staged[start:staged.index('}  // namespace', start)]
    (out/'PlatformActions.inc').write_text(gate + actions)
    for test_file in (DPU.parent/'tests/sleep-scanout.cpp', patch_display.HERE/'test_scanout.cpp',
                      patch_display.HERE/'test_transition.cpp', patch_display.HERE/'test_platform.cpp'):
        sp.run(['/usr/bin/clang++', '-std=c++20', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                '-fno-sanitize-recover=all', '-I', out, '-I', ROOT/'y700_refresh',
                *flags, test_file, '-o', out/test_file.stem], check=True)
        sp.run([out/test_file.stem], check=True)
    power = staged[staged.index('void coldSleep(unsigned seq)'):staged.index('void coldDsiNote(')]
    wake = staged[staged.index('bool coldWake(unsigned seq,'):staged.index('void publishY700Ready(')]
    (out/'ColdActions.inc').write_text(power + wake + actions[actions.index('void sleepScanoutPostResume()'):])
    src = (DPU.parent/'tests/cold-path.cpp').read_text()
    if os.environ.get('Y700_TM03'):
        # The fault matrix repeatedly rebuilds the complete register map.
        flags.append('-O1')
        shutil.copyfile(patch_display.HERE/'test_vig.inc', out/'test_vig.inc')
        src = once(src, 'static Boot boot(', '#include "test_vig.inc"\nstatic Boot boot(')
        src = once(src, '  return b;', '''  for (auto [pa, value] : seedBoard(m, y700refresh::kModes[0])) b.words[pa] = value;
  return b;''')
        # The hardware version survives a power collapse, unlike the LUT.
        src = once(src, '  void powerOnHosts()\n  {', '''  void powerOnHosts()
  {
    for (unsigned i = 0; i < 2; ++i) reg[kMdp+kPipes[i].base+0xa00] = scale::kQseed4Version;''')
        # CTL0 flushes VIG0/1 and LM0/1 on Y700, not four VIGs and four LMs.
        src = once(src, '== 0xa04603c7u', '== 0xa04200c3u')
    for edge, old, new in ((3,10000,11000), (4,10000,1000), (5,5000,3000)):
        key = f'up[{edge}].us - up[{edge-1}].us >= '
        src = once(src, key+str(old), key+str(new))
    src = once(src, 'bool failDsiPll =', 'unsigned drop = 0;\n  bool failDsiPll =')
    src = once(src, 'if (failDcs ||', 'if (l == 0 && drop) { --drop; return; }\n    if (failDcs ||')
    src = once(src, 'int main()', '''
static void y700Retry(unsigned drop) {
  Model m;
  boot(m);
  Snapshot s;
  const char *why = "";
  CHECK(capture(m, kMdssDepth, s, &why));
  CHECK(powerOff(m, s).ok);
  m.collapseMmcx();
  m.drop = drop;
  const Report on = powerOn(m, s, kMdssDepth);
  CHECK(on.ok == (drop < 3));
  CHECK(on.dcsFailed == drop);
  CHECK(on.dcsSent == (drop < 3 ? kPanelOnCount + 2 : 0));
  noViolations(m);
}
int main()''')
    src = once(src, '  dcsFailsUndo();', '  dcsFailsUndo();\n  for (unsigned n=1;n<=3;++n) y700Retry(n);')
    src = once(src, 'int main()', '#include "test_repeated.inc"\nint main()')
    src = once(src, '  refusals();', '  refusals();\n  repeated::exercise();')
    shutil.copyfile(patch_display.HERE/'test_repeated.inc', out/'test_repeated.inc')
    (out/'test.cpp').write_text(src)
    sp.run(['/usr/bin/clang++', '-std=c++20', '-fsanitize=address,undefined', '-I', out, '-I', DPU,
            '-fno-sanitize-recover=all', '-I', ROOT/'y700_refresh', *flags,
            out/'test.cpp', '-o', out/'test'], check=True)
    sp.run([out/'test'], check=True)


def compile_slice(out):
    from additions import check_calls
    sdk = Path(sp.check_output(['xcrun', '--show-sdk-path'], text=True).strip())
    obj = out/'DpuSlices.o'
    flags = '''-target arm64e-apple-macosx26.0 -std=c++20 -mkernel -fapple-kext -fno-c++-static-destructors
        -fstack-usage -ffreestanding -fno-exceptions -fno-rtti -mno-red-zone -ffixed-x18 -fno-jump-tables
        -mgeneral-regs-only -fno-builtin -DKERNEL -DKERNEL_BUILD -D__APPLE_API_PRIVATE -D__APPLE_API_UNSTABLE
        -D__APPLE_API_OBSOLETE -D__APPLE_API_EVOLVING -O2'''.split()
    if os.environ.get('Y700_TM03'):
        flags.append('-DY700_TM03')
    inc = [out, DPU, DPU.parent/'dpu', *(COMMON/d for d in ('include','irq','log','smmu'))]
    sp.run(['/usr/bin/clang++', *flags, '-isystem', sdk/'System/Library/Frameworks/Kernel.framework/Headers',
            '-include', ROOT/'y700_dp/KernelTarget.h', *['-I'+str(p) for p in inc],
            '-c', out/'DpuSlices.cpp', '-o', obj], check=True)
    usage = max(int(line.split('\t')[1]) for line in obj.with_suffix('.su').read_text().splitlines())
    assert usage < 4096 and b'___chkstk_darwin' not in obj.read_bytes(), usage
    check_calls(obj)
    print('PASS CSOT PP8807HB1-1 arm64e, maximum static stack', usage)
    return obj


def install(w, k):
    out = w/'cold-panel'
    prepare(out)
    obj = compile_slice(out)
    target = k/'Sm8750Dpu'/obj.name
    def exports(path):
        return set(sp.check_output(['llvm-nm', '-gj', '--defined-only', path], text=True).split())
    assert exports(obj) == exports(target) | {'_y700_scanout_blocked'}, exports(obj) ^ exports(target)
    shutil.copyfile(obj, target)
