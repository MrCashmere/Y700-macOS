# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Stage the Y700 flip service with selected upstream UBWC routines."""
from pathlib import Path
import json
import shutil
import os
import subprocess as sp
from display import HERE, ROOT, board_header, once, span

SOC = Path('drivers/soc/display/Sm8750Dpu')
I = ROOT/'y700-macos'/SOC
ALLOW = '((pa < kMdp || pa > kMdp + kMdpBytes - 4) && !ubwc::isMdssWord(pa))'


def section(s, begin, end):
    start = s.index(begin)
    return s[start:s.index(end, start)]


def smmu(s):
    s = once(s, '#include "DpuSurvey.h"', '#include "DpuSurvey.h"\n#include "DpWindow.h"')
    s = once(s, 'constexpr unsigned kTablePages = kCursorL3FirstPage + kCursorSlots * kCursorL3PerSlot;   // 146 pages, 584 KiB, contiguous',
             '''constexpr unsigned kDpFirstPage = kCursorL3FirstPage + kCursorSlots * kCursorL3PerSlot;
constexpr unsigned kTablePages = kDpFirstPage + y700window::total*y700window::l3;
static_assert(kCursorWindowBase + kCursorSlots*kCursorSlotBytes <= y700window::first);
static_assert(kTablePages == 214 && kSlotPages >= y700window::ptes);''')
    return once(s, '  clean(t.cpu, size_t(kTableBytes));', '''  for (unsigned k=0; k<y700window::total*y700window::l3; ++k)
    l2[(y700window::first>>21)+k] = tableDesc(t.pagePa(kDpFirstPage+k));
  clean(t.cpu, size_t(kTableBytes));''')


def panel_scale(s):
    # This board has exactly two 952x3040 source-split pipes. Reuse the
    # verified survey, then capture each scaler from the live boot layout.
    s = once(s, '#include "DpuScale.h"', '#include "PanelScale.h"')
    s = span(s, '    scaleReady = path.count == 4;', '    static_assert(kPanelWidth == 1904')
    s = once(s, '    if (scaleReady || ubwcReady) {', '''    static_assert(scale::kHalfSupportH + 1 == y700frame::seamSamples);
    scaleReady = ubwcReady && s.ctls[0].fetchActive == 0x30000 && s.ctls[0].intfActive == 6;
    for (unsigned i = 0; i < path.count && scaleReady; ++i) {
      auto &saved = scaling[i];
      const auto b = kMdp + kPipes[path.pipe[i].pipe].base;
      scaleReady = scale::capture(hw, b, saved, kPanelWidth, kPanelHeight) &&
                   saved.x == i * (kPanelWidth / 2) && !saved.y &&
                   saved.w == kPanelWidth / 2 && saved.h == kPanelHeight &&
                   saved.value[2] == plainRows[i].opMode && hw.rd(b + kOutXy) == saved.x;
    }
    if (scaleReady || ubwcReady) {''')
    s = once(s, 'if (!scaleReady) return refuse(r,', 'if (!scaleReady || !producerComplete) return refuse(r,')
    # Check geometry changes, including a late latch, before releasing
    # the previous slot. Unchanged-size frame flips need no extra reads.
    s = once(s, '  void programBase(const Target &t)', '''  bool scalePending = false;
  bool nativeGeometry(unsigned i) {
    const auto b = kMdp + kPipes[i].base;
    return hw.rd(b + kSrcSize) == scaling[i].value[0] && hw.rd(b + kSrcXy) == scaling[i].value[1] &&
           hw.rd(b + kOutSize) == scaling[i].value[0] && hw.rd(b + kOutXy) == scaling[i].value[1] &&
           hw.rd(b + 0xa04) == scaling[i].value[12];
  }
  bool confirmScale() {
    if (!scalePending) return true;
    if (!programmedValid) return false;
    const bool ok = isScaled(programmed)
      ? panelScale::matches([this](uint64_t pa){ return hw.rd(pa); }, programmed.sourceWidth, programmed.sourceHeight)
      : nativeGeometry(0) && nativeGeometry(1);
    if (ok) scalePending = false;
    else programmedValid = false;
    return ok;
  }
  void programBase(const Target &t)''')
    s = once(s, '    const bool compressed = t.flagsStride != 0;',
             '''    if (scaleReady && scaleChanged) scalePending = true;
    const bool compressed = t.flagsStride != 0;''')
    s = once(s, '    Latch l = waitLatch(beforeSeq, mask);',
             '''    Latch l = waitLatch(beforeSeq, mask);
    if (l.ok && !confirmScale()) l.ok = false;''')
    s = once(s, '        active |= 1u << kPipes[p.pipe].activeBit;', '''        active |= 1u << kPipes[p.pipe].activeBit;
        if (scaleReady && !nativeGeometry(i)) return;''')
    s = once(s, '      slots.shown = slots.pending = -1;\n    }\n    unlatched = false;',
             '''      slots.shown = slots.pending = -1;
      scalePending = false;
    } else if (!confirmScale()) return;
    unlatched = false;''')
    s = once(s, 'const auto image = y700frame::native(kPanelWidth, kPanelHeight);',
             'const auto image = y700frame::native(w, h);')
    s = once(s, 'if (!image.tiled() || r.width != image.width',
             '''if (!image.tiled() || (upscale && !y700frame::panelUpscale(w, h, image.bytes)) ||
        r.width != image.width''')
    s = once(s, 'tiled ? y700frame::native(kPanelWidth, kPanelHeight)', 'tiled ? y700frame::native(sw, sh)')
    s = once(s, '  if (r.format == y700frame::kUbwc) {', '''  const bool upscale = y700frame::panelUpscale(w, h) && !r.sourceX && !r.sourceY &&
                       r.sourceWidth == w && r.sourceHeight == h && r.width == w && r.height == h;
  if ((w != kPanelWidth || h != kPanelHeight || r.sourceX || r.sourceY) && !upscale) {
    n.result = kSm8750DpuFlipSize;
    return n;
  }
  const bool compact = upscale && r.rowBytes == uint64_t(w) * 4 && !(r.rowBytes % 16);
  if (r.format == y700frame::kUbwc) {''')
    # A 1524-pixel BGRA row can be 6096 bytes. Never round it to a padded
    # pitch, which would shift the beginning of every subsequent line.
    return once(s, 'r.rowBytes % kRowAlign) n.result = kSm8750DpuFlipStride;',
                '(r.rowBytes % kRowAlign && !compact)) n.result = kSm8750DpuFlipStride;')


def flip(old, new):
    # Keep the I ladder, cursor handling, fault rollback and V5 request size.
    s = once(old, '#include "DpuScale.h"', '''#include "DpuScale.h"
#include "DpuUbwc.h"
#include "Layout.h"''')
    s = span(s, 'struct Target {', 'constexpr uint32_t rectAddress',
             section(new, 'struct Target {', 'constexpr uint32_t rectAddress'))
    s = span(s, 'inline bool sameTarget(', '// The surface rules',
             section(new, 'inline bool sameTarget(', '// The surface rules'))
    s = once(s, 'if (r.format != kFourccBgra) n.result', '''if (r.format == y700frame::kUbwc) {
    const auto image = y700frame::native(kPanelWidth, kPanelHeight);
    if (!image.tiled() || r.width != image.width || r.height != image.height ||
        r.sourceX || r.sourceY || w != image.width || h != image.height)
      n.result = kSm8750DpuFlipSize;
    else if (r.planes != 1) n.result = kSm8750DpuFlipPlanes;
    else if (r.rowBytes != image.pitch) n.result = kSm8750DpuFlipStride;
    else if (r.offset % 4096) n.result = kSm8750DpuFlipAlign;
    else if (r.offset > smmu::kSlotBytes ||
             r.offset + image.bytes + 4096 > smmu::kSlotBytes - smmu::kGuardPages * 4096ull)
      n.result = kSm8750DpuFlipSize;
    else n.bytes = image.bytes;
    return n;
  }
  if (r.format != kFourccBgra) n.result''')
    s = once(s, 'struct Stats {', '''struct Stats {
  uint64_t compressedFlips = 0, decodeErrors = 0;''')
    s = once(s, '  Config cfg;', '''  Config cfg;
#include "DpBank.inc"
  ubwc::PlainRows plainRows[4];
  bool ubwcReady = false;''')
    program = section(new, '  void programBase(', '  void program(const Target')
    if not os.environ.get('Y700_TM03'):
        program = once(program, 'scale::kPixelExtension', '(1u << 31)')
    s = span(s, '  void programBase(', '  void program(const Target', program)
    if os.environ.get('Y700_TM03'):
        decoder = '#include "PanelDecoder.inc"\n'
        before_flip = 'if (!noteDecodeErrors()) return refuse(r, kSm8750DpuFlipLatch);'
        during_watch = 'if (noteDecodeErrors() && current.flagsStride && st.decodeErrors)'
    else:
        decoder = section(new, '  void noteDecodeErrors()', '  void noteLatchTimeout(')
        before_flip = 'noteDecodeErrors();'
        during_watch = 'noteDecodeErrors();\n      if (current.flagsStride && st.decodeErrors)'
    s = once(s, '  void noteLatchTimeout(', decoder + '  void noteLatchTimeout(')
    # Resume invalidates the shadow snapshot. A stopped engine cannot rely
    # on it to retire a timed-out revert, even after CTL_FLUSH clears.
    settled = '    if (!unlatched || (hw.rd(path.flushPa()) & mask)) return;'
    s = once(s, settled, settled + '''
    if (state == State::failed && !programmedValid) {
      if (!path.ok || !path.count || !sameTarget(programmed, Target{})) return;
      uint32_t active = 0;
      for (unsigned i = 0; i < path.count; ++i) {
        const auto &p = path.pipe[i];
        const auto b = kMdp + kPipes[p.pipe].base;
        active |= 1u << kPipes[p.pipe].activeBit;
        if (hw.rd(b + kSrc0Addr) != p.addr[0] || hw.rd(b + kYStride0) != p.ystride0 ||
            hw.rd(b + kSrcFormat) != p.format[0] || (hw.rd(b + kMultirect) & 1u) != unsigned(p.multirect) ||
            (p.multirect && (hw.rd(b + kSrc1Addr) != p.addr[1] || hw.rd(b + kSrcFormatRec1) != p.format[1])) ||
            (ubwcReady && (hw.rd(b + kOpMode) != plainRows[i].opMode ||
                           hw.rd(b + kSrc2Addr) != plainRows[i].flagsAddress ||
                           hw.rd(b + kYStride1) != plainRows[i].flagsStride))) return;
      }
      if (hw.rd(path.ctlPa() + kCtlPipeActive) != active ||
          hw.rd(path.ctlPa() + kCtlFetchActive) != active) return;
      current = Target{};
      slots.shown = slots.pending = -1;
    }''')
    s = once(s, '    if (scaleReady) {\n      programmed = Target{};', '''    static_assert(kPanelWidth == 1904 && kPanelHeight == 3040 && kSplashStride == 7616);
    ubwcReady = path.ctl == 0 && path.count == 2 && path.flushMask == 3 &&
                s.ctls[0].layerActive == 3 && s.ctls[0].pipeActive == 0x30000;
    for (unsigned i = 0; i < path.count && ubwcReady; ++i) {
      const PipeState &ps = path.pipe[i];
      const auto &p = s.pipes[ps.pipe];
      const uint32_t half = kPanelWidth / 2;
      ubwcReady = ps.pipe == i && kPipes[i].vig && !ps.multirect && !ps.offset[0] &&
                  p.srcXy == i*half && p.outXy == i*half &&
                  p.srcSize == (kPanelHeight << 16 | half) && p.outSize == p.srcSize &&
                  !(p.opMode & ubwc::kOpModeDecompress);
      if (ubwcReady) plainRows[i].capture(hw, kMdp + kPipes[i].base);
    }
    hw.note("Y700 UBWC VIG0/1: %s", ubwcReady ? "ready" : "linear only");
    if (scaleReady || ubwcReady) {
      programmed = Target{};''')
    s = once(s, '    const Need need = checkSurface(r);', '''    const bool tiled = r.format == y700frame::kUbwc;
    if (tiled && (!ubwcReady || !producerComplete || st.decodeErrors))
      return refuse(r, kSm8750DpuFlipFormat);
    const Need need = checkSurface(r);''')
    s = once(s, '    const Target t{smmu::slotIova(unsigned(s)) + uint32_t(r.offset), uint32_t(r.rowBytes), true, r.sourceX, r.sourceY, sw, sh};',
             '''    const uint32_t start = smmu::slotIova(unsigned(s)) + uint32_t(r.offset);
    const auto image = tiled ? y700frame::native(kPanelWidth, kPanelHeight) : y700frame::Image{};
    const Target t{start + uint32_t(image.flagsBytes), uint32_t(r.rowBytes), true,
                   r.sourceX, r.sourceY, sw, sh, tiled ? start : 0, image.flagsPitch};''')
    s = once(s, '    if (baseChanged) ++st.flips;', '''    if (baseChanged && tiled && ++st.compressedFlips == 1)
      hw.note("Y700 UBWC first latch: %ux%u row %u flags %u",image.width,image.height,image.pitch,image.flagsPitch);
    if (baseChanged) ++st.flips;''')
    s = once(s, '    if (state == State::ready) settle();', '''    if (state == State::ready) {
      settle();
      ''' + before_flip + '''
      if (current.flagsStride && st.decodeErrors) {
        Sm8750DpuFlipRequest boot{};
        if (toBoot(boot) != kSm8750DpuFlipShown) return refuse(r, kSm8750DpuFlipLatch);
      }
    }''')
    s = once(s, '    if (state == State::ready && (slots.shown >= 0 || cursorSlots.shown >= 0)) {', '''    if (state == State::ready && (slots.shown >= 0 || cursorSlots.shown >= 0)) {
      settle();
      ''' + during_watch + ''' {
        Sm8750DpuFlipRequest boot{};
        toBoot(boot);
      }''')
    if os.environ.get('Y700_TM03'):
        s = panel_scale(s)
        s = once(s, '    const smmu::EnableResult r = smmu::enableBank(', '''    if (!dpRememberRoute(m)) {
      hw.note("Y700 DPU: SMMU route changed since survey");
      return false;
    }
    const smmu::EnableResult r = smmu::enableBank(''')
        s = once(s, '    smmuOn = true;', '    dpSctlr = now.sctlr;\n    smmuOn = true;')
    s = once(s, '    if (!smmuOn) return true;', '''    if (!smmuOn) return true;
    if (dpHeld || dpPinned()) {
      dpDeferredStop = true;
      hw.note("DP windows still in use, deferring bank restore");
      return false;
    }''')
    return s


def kernel(s, gop):
    # A failed revert can disable flips while CTL0 still owns the old surface.
    # Serialize this answer with the watch, panel pause and the last flush.
    s = span(s, '  if (!__atomic_load_n(&gServing, __ATOMIC_ACQUIRE)) {',
             '  IOLock *lock = __atomic_load_n(&gLock, __ATOMIC_ACQUIRE);')
    s = once(s, '  const bool before = gFlipper.watching();', '''  if (!__atomic_load_n(&gServing, __ATOMIC_ACQUIRE)) {
    r->result = kSm8750DpuFlipOff;
    if (!r->surface && !r->keepBase) {
      if (gFlipper.state == flip::State::failed && gFlipper.unlatched) gFlipper.settle();
      const auto &f = gFlipper;
      const bool busy = f.unlatched || f.current.surface || f.cursorCurrent.visible() ||
                        f.slots.shown >= 0 || f.slots.pending >= 0 ||
                        f.cursorSlots.shown >= 0 || f.cursorSlots.pending >= 0;
      r->result = busy ? kSm8750DpuFlipLatch : kSm8750DpuFlipShown;
    }
    r->latchUs = r->workUs = r->latched = 0;
    r->latchTimeAbs = r->latchSeq = 0;
    IOLockUnlock(lock);
    return true;
  }
  const bool before = gFlipper.watching();''')
    # Match the IOSurface symbols used by the pinned v0.15 display driver.
    declarations = [next(line for line in gop.splitlines() if (name+'(') in line and '__asm' in line)
                    for name in ('ioSurfaceMemory', 'ioSurfaceProhibitsUseCount',
                                 'ioSurfaceIncrementUseCount', 'ioSurfaceDecrementUseCount')]
    s = once(s, 'namespace sm8750dpu {\nnamespace smmu {',
             'class IOSurface;\n'+'\n'.join(declarations)+'\nnamespace sm8750dpu {\nnamespace smmu {')
    # The SDK omits two private headers. Use the declarations and the arm64
    # VM_WIMG values from XNU's kern/cpu_data.h and vm/arm memory_types.h.
    s = once(s, '#include <kern/cpu_data.h>', '''extern "C" kern_return_t clear_wait(thread_t, wait_result_t);
extern "C" void disable_preemption(void) __asm__("__disable_preemption");
extern "C" void enable_preemption(void) __asm__("__enable_preemption");
extern "C" void y700_register_idle_counts(struct sysctl_oid *);''')
    s = once(s, '#include <vm/memory_types.h>', 'enum {VM_WIMG_MASK=0xff, VM_WIMG_WCOMB=6};')
    s = once(s, 'pa < kMdp || pa > kMdp + kMdpBytes - 4', ALLOW)
    s = once(s, 'MDSS top is read only here; nothing outside the DPU', 'only the three shared UBWC words outside MDP')
    s = once(s, 'bootArg("sm8750-dpu-flip", 1)', 'bootArg("yf", 1)')
    s = once(s, '  const auto target = gFlipper.current;', '''  const auto target = gFlipper.current;
  if (target.flagsStride) { IOLockUnlock(lock); return kIOReturnUnsupported; }''')
    s = once(s, '  sysctl_register_oid(&oid);', '  y700_register_idle_counts(&oid);')
    # Access counters by field name in this translation unit, never by offsets
    # from the old prebuilt. Keep the existing sysctl ABI and power policy.
    counts = (ROOT/'y700_refresh/idle_counts.cpp').read_text()
    counts = span(counts, '#ifndef Y700_COUNTS_HOST_TEST', 'namespace {', '')
    counts = span(counts, '  if (!hw[', '\n}', '  return sm8750dpu::gHw.irqCount();')
    counts = counts.replace('&gServing', '&sm8750dpu::gServing').replace('&gVsyncSeq', '&sm8750dpu::gVsyncSeq')
    s = once(s, '  uint32_t smmuRd(uint32_t off)', '''  bool dpUse(void *object, void *md) {
    auto *surface = static_cast<IOSurface *>(object);
    if (!static_cast<OSObject *>(object)->metaCast("IOSurface") ||
        ioSurfaceMemory(surface) != md || ioSurfaceProhibitsUseCount(surface)) return false;
    ioSurfaceIncrementUseCount(surface);
    return true;
  }
  void dpUnuse(void *object) { ioSurfaceDecrementUseCount(static_cast<IOSurface *>(object)); }
  uint64_t dpWrites() const { return smmuStores; }
  uint32_t smmuRd(uint32_t off)''')
    return s + '\n' + counts + '\n#include "DpMemory.inc"\n'


def check_headers(flip, *stages):
    name = 'ErhaiDpuBoard.h'
    header = (flip/name).read_bytes()
    for stage in stages:
        if not header or (stage/name).read_bytes() != header:
            raise ValueError('inconsistent display board header in ' + stage.name)


def prepare(out, up):
    out.mkdir()
    src = up/SOC
    for name in ('DpuUbwc.h', 'DpuScaleLut.h'):
        shutil.copyfile(src/name, out/name)
    if os.environ.get('Y700_TM03'):
        # v0.15 computes one phase progression across the split, including
        # the neighbouring samples that the filter needs at the seam.
        shutil.copyfile(src/'DpuScale.h', out/'DpuScale.h')
        shutil.copyfile(HERE/'PanelScale.h', out/'PanelScale.h')
    shutil.copyfile(up/'drivers/common/include/SurfacePixels.h', out/'SurfacePixels.h')
    board_header(out)
    staged = flip((I/'DpuFlip.h').read_text(), (src/'DpuFlip.h').read_text())
    if os.environ.get('Y700_TM03'):
        staged = '#define Y700_TM03 1\n' + staged
    (out/'DpuFlip.h').write_text(staged)
    (out/'DpuSmmu.h').write_text(smmu((I/'DpuSmmu.h').read_text()))
    gop = (src.parent/'NativeGopDisplay/NativeGopDisplay.cpp').read_text()
    body = kernel((I/'DpuFlip.cpp').read_text(), gop)
    if os.environ.get('Y700_TM03'):
        import shot
        body = shot.dpu(body)
        body = once(body, '  const bool ready = gFlipper.state == flip::State::ready;\n  IOLockUnlock(lock);',
                    '''  const bool ready = gFlipper.state == flip::State::ready;
  const bool scaling = ready && gFlipper.scaleReady;
  IOLockUnlock(lock);
  owner->setProperty("Y700QseedScaleReady", scaling);''')
        shutil.copyfile(up/'drivers/common/include/Sm8750Bandwidth.h', out/'Sm8750Bandwidth.h')
        body = once(body, '  gOwner = owner;', '''  gOwner = owner;
  y700_bw_sleep(false);''')
        body = '#include "Bandwidth.h"\n' + body + '\n#include "Bandwidth.inc"\n'
    (out/'DpuFlip.cpp').write_text(body)
    cursor = once((I/'DpuCursor.h').read_text(), 'int32_t(kPanelWidth / 2)', 'int32_t(kPanelWidth)')
    cursor = once(cursor, '(c.layerActive & 0xfu) != 0xfu', 'c.layerActive != 3')
    cursor = once(cursor, 'unsigned m = 0; m < 4;', 'unsigned m = 0; m < 2;')
    (out/'DpuCursor.h').write_text(cursor)


def build(out, up):
    prepare(out, up)
    test(out)
    common = ROOT/'y700-macos/drivers/common'
    headers = Path(sp.check_output(['xcrun', '--show-sdk-path'], text=True).strip())/'System/Library/Frameworks/Kernel.framework/Headers'
    flags = ['-target', 'arm64e-apple-macosx26.0', '-std=c++20', '-mkernel', '-fapple-kext',
             '-fno-c++-static-destructors', '-fstack-usage', '-ffreestanding', '-fno-exceptions', '-fno-rtti',
             '-mno-red-zone', '-ffixed-x18', '-fno-jump-tables', '-mgeneral-regs-only', '-fno-builtin',
             '-DKERNEL', '-DKERNEL_BUILD', '-D__APPLE_API_PRIVATE', '-D__APPLE_API_UNSTABLE',
             '-D__APPLE_API_OBSOLETE', '-D__APPLE_API_EVOLVING', '-isystem', headers,
             '-include', ROOT/'y700_dp/KernelTarget.h', '-O2', '-I', HERE, '-I', out, '-I', I]
    for part in ('irq', 'include', 'log', 'smmu'):
        flags.extend(['-I', common/part])
    sp.run(['/usr/bin/clang++', *flags, '-c', out/'DpuFlip.cpp', '-o', out/'DpuFlip.o'], check=True)


def test(out):
    original = (I/'tests/dpu_flip_host.cpp').read_text()
    model = original.split('static void testTables()')[0]
    model += section(original, 'static Sm8750DpuCursorRequest curReq(', 'static void testCursorPlane()')
    model = once(model, 'pa < kMdp || pa > kMdp + kMdpBytes - 4', ALLOW)
    model = once(model, '  bool syncStuck = false,', '  uint32_t dropReg = ~0u;\n  bool syncStuck = false,')
    model = once(model, '    writes.push_back({off, v});',
                 '    if (off == dropReg) return;\n    writes.push_back({off, v});')
    model = once(model, '  bool latchNever = false,', '  uint64_t dropOnce = 0;\n  bool latchNever = false,')
    model = once(model, '    writes.push_back({pa, v});',
                 '    if (pa == dropOnce) { dropOnce = 0; return; }\n    writes.push_back({pa, v});')
    model = once(model, '  int refs = 0;', '  int refs = 0, uses = 0;')
    model = once(model, '  void smmuWr(uint32_t off, uint32_t v)', '''
  bool dpUse(void *s, void *md) {
    if (s != md) return false;
    ++static_cast<FakeSurface *>(s)->uses;
    return true;
  }
  void dpUnuse(void *s) { --static_cast<FakeSurface *>(s)->uses; }
  void smmuWr(uint32_t off, uint32_t v)''')
    model = once(model, '  void smmuWr(uint32_t off, uint32_t v)',
                 '  size_t dpWrites() const { return smmu.writes.size(); }\n  void smmuWr(uint32_t off, uint32_t v)')
    model = once(model, 'kOutSize, kOutXy, kMultirect}', '''kOutSize, kOutXy, kMultirect, kSrc2Addr, kYStride1,
                         kOpMode, kUnpack, kUbwcStatic, kFetchConfig, kCdpCntl, kCreqLut0, kCreqLut1}''')
    model = once(model, 'set(b + kSrcXy, v && variant == 0 ? 1696 : 0);',
                 '''set(b + 0xa00, scale::kQseed4Version);
      set(b + kSrcXy, v && variant == 0 ? 952 : 0);
      set(b + kOutXy, v ? 952 : 0);''')
    model = model.replace('2400u << 16 | 1696', '3040u << 16 | 952').replace('6784', '3808')
    model = once(once(model, 'r.width = 3392;', 'r.width = 1904;'), 'r.height = 2400;', 'r.height = 3040;')
    (out/'panel_model.inc').write_text(model)
    body = (out/'DpuFlip.cpp').read_text()
    (out/'FlipFunction.inc').write_text(section(body, 'void flipPanelEnd(', 'bool vsyncFunction('))
    tests = ['test_panel', 'test_boot_reply', 'test_windows']
    if os.environ.get('Y700_TM03'):
        # Exercise the producer as well as the consumer. A hand-built V5
        # request alone misses early rejections in waitFrame and dpuFlip.
        import display
        internal = display.panel(display.adapt((ROOT/'y700-macos'/display.GOP).read_text(), ''))
        send = section(internal, 'bool NativeGopDisplay::dpuFlip(', '// On the work loop: a job swaps wait for')
        (out/'PanelSend.inc').write_text(send)
        (out/'PanelOwner.inc').write_text(section(internal, '    bool fBootPending = false;', '    // A missing layer zero') +
                                         section(internal, '    static bool uncertainFlip(', '\n};'))
        (out/'PanelRun.inc').write_text(section(internal, 'void NativeGopDisplay::runJob(',
                                                 'IOService *NativeGopDisplay::ensureGpu()'))
        (out/'ScanoutRead.inc').write_text(section(body, 'IOReturn scanoutRead(', '// The flip and slice workers'))
        tests.append('test_readout')
    for name in tests:
        sp.run(['/usr/bin/clang++', '-std=c++20', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                '-fno-sanitize-recover=all', '-I', out, '-I', HERE, '-I', I, '-I', I/'tests',
                '-I', I.parent/'NativeGopDisplay', '-I', ROOT.parent/'turnip-upstream-015/drivers/soc/gpu',
                HERE/(name+'.cpp'), '-o', out/name], check=True)
        sp.run([out/name], check=True)


def install(out, k):
    d = k/'Sm8750Dpu'
    listing = d/'objects.json'
    objects = json.loads(listing.read_bytes())
    objects.remove('/build/native-kexts/Sm8750Dpu/Y700IdleCounts.o')
    assert objects.count('/build/native-kexts/Sm8750Dpu/DpuFlip.o') == 1
    shutil.copyfile(out/'DpuFlip.o', d/'DpuFlip.o')
    listing.write_text(json.dumps(objects))


if __name__ == '__main__':
    import tempfile
    with tempfile.TemporaryDirectory() as tmp:
        build(Path(tmp)/'panel', ROOT.parent/'turnip-upstream-015')
