# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build only the sleep slice against the TB322FC board, leaving the TM flip path intact."""
from pathlib import Path
import hashlib
import os
import shutil
import subprocess as sp
import sys
from . import patch_display
from .patch_display import once

ROOT = Path(__file__).resolve().parents[1]
COMMON = ROOT/'y700-macos/drivers/common'
DPU = ROOT/'y700-macos/drivers/soc/display/Sm8750Dpu'
DONOR = ROOT.parent/'chenyuhao0628-legion-y700'


def prepare(out):
    out.mkdir()
    board = DONOR/'boards/elden/board.toml'
    patch = DONOR/'patches/v0.15.0-elden/02-display-dpu-backlight.patch'
    for path, sha in (
        (board, 'ea7631ca4c39386992ecded831ff08261e70a3884704bc0ba9e0f27bd8c76cb6'),
        (board.with_name('gop.toml'), '97aea0ae814e8a3b953496966f7bee19d53d566740d714fe5b980efcc6ad3e88'),
        (patch, '470e50b118ebe986ffaff9a9690b9d405dc641a55abeebd9d331109625149c87'),
    ):
        if hashlib.sha256(path.read_bytes()).hexdigest() != sha:
            raise ValueError(path)
    sp.run([sys.executable, '-B', DPU.parent/'dpu/board-header.py', board, out/'ErhaiDpuBoard.h'], check=True)
    shutil.copyfile(DPU/'DpuCold.h', out/'DpuCold.h')
    (out/'SleepScanout.h').write_text(patch_display.scanout((DPU.parent/'dpu/SleepScanout.h').read_text()))
    shutil.copyfile(patch_display.HERE/'ScanoutCycle.h', out/'ScanoutCycle.h')
    # chenyuhao0628/legion-y700-gen4-macos, patch 02. Stop before the refresh-rate changes.
    edits = patch.read_text().split('diff --git a/drivers/soc/display/Sm8750Dpu/DpuCold.h ', 1)[1]
    edits = edits[edits.index('--- a/'):edits.index('@@ -944,')]
    sp.run(['git', 'apply', '-p5', '-'], cwd=out, input=edits, text=True, check=True)
    # Avoid placing an entire register snapshot on XNU's interrupt stack.
    header = out/'DpuCold.h'
    header.write_text(once(patch_display.capture(header.read_text()), 's = Snapshot();',
                           'static constexpr Snapshot clean{}; s = clean;'))
    if os.environ.get('Y700_TM03_PANEL_144'):
        if not os.environ.get('Y700_TM03'):
            raise ValueError('144 Hz requires TM03')
        # Losing one posted write can leave a wrong period despite advancing
        # counters. Use the same six stable fields on entry and after start.
        end = '  s.valid = true;\n  return true;'
        body = once(header.read_text(), 'struct Snapshot {', '''constexpr bool panelTiming(unsigned k) {
  constexpr uint64_t first = kMdp + kIntfBase + kIntfStride;
  const uint64_t pa = kMdss + kDpu.off[k];
  if (pa < first || pa >= first + 2*kIntfStride) return false;
  const auto off = (pa-first) % kIntfStride;
  return off == kIntfHsyncCtl || off == kIntfVsyncPeriod || off == kIntfVsyncWidth ||
         off == kIntfDispVStart || off == kIntfDispVEnd || off == kIntfProgFetch;
}
struct Snapshot {''')
        body = once(body, end, '''  if (depth >= kMdssDepth)
    for (unsigned k = 0; k < kDpu.n; ++k)
      if (panelTiming(k) && s.dpu[k] == ~0u) return *why = "INTF timing unreadable", false;
''' + end)
        header.write_text(once(body, '  if (!io.wr(kMdp + kTopIntr2En,', '''  for (unsigned k = 0; k < kDpu.n; ++k)
    if (panelTiming(k) && io.rd(kMdss + kDpu.off[k]) != s.dpu[k]) return false;
  if (!io.wr(kMdp + kTopIntr2En,'''))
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
