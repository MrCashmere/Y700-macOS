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
    # V5 uses the two source-split pipes, without the 4-pipe QSEED mode.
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
                 '''set(b + kSrcXy, v && variant == 0 ? 952 : 0);
      set(b + kOutXy, v ? 952 : 0);''')
    model = model.replace('2400u << 16 | 1696', '3040u << 16 | 952').replace('6784', '3808')
    model = once(once(model, 'r.width = 3392;', 'r.width = 1904;'), 'r.height = 2400;', 'r.height = 3040;')
    (out/'panel_model.inc').write_text(model)
    tests = ['test_panel', 'test_windows']
    if os.environ.get('Y700_TM03'):
        body = (out/'DpuFlip.cpp').read_text()
        (out/'ScanoutRead.inc').write_text(section(body, 'IOReturn scanoutRead(', '// The flip and slice workers'))
        tests.append('test_readout')
    for name in tests:
        sp.run(['/usr/bin/clang++', '-std=c++20', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                '-fno-sanitize-recover=all', '-I', out, '-I', HERE, '-I', I, '-I', I/'tests',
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
