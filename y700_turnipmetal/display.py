# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Prepare I display sources against the v0.15 GPU frame and surface contracts."""
from pathlib import Path
import os
import re
import subprocess as sp
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
sys.path.insert(0, str(ROOT))
from y700_ci import elden

GOP = Path("drivers/soc/display/NativeGopDisplay/NativeGopDisplay.cpp")


def board_header(out):
    generator = ROOT/'y700-macos/drivers/soc/display/dpu/board-header.py'
    sp.run([sys.executable, '-B', generator, elden.panel(out), out/'ErhaiDpuBoard.h'], check=True)


def once(s, old, new):
    if s.count(old) != 1:
        raise ValueError(f"unexpected GOP source at {old!r}")
    return s.replace(old, new)


def span(s, start, end, replacement=""):
    i = s.index(start)
    j = s.index(end, i + len(start))
    return once(s, s[i:j], replacement)


def adapt(s, declarations):
    if os.environ.get('Y700_TM03'):
        s = '#define Y700_TM03 1\n' + s
    s = once(s, '#include "DisplayHold.h"', '#include "Frame.h"')
    s = once(s, 'uint64_t ioSurfacePlaneHeight(', declarations + 'uint64_t ioSurfacePlaneHeight(')
    s = once(s, "// A cursor surface's glyph rectangle", '#include "Image.inc"\n' + "// A cursor surface's glyph rectangle")
    s = once(s, 'Mapped *mapped, bool base)\n{', '''Mapped *mapped, bool base)
{
    if (y700Image(surface).layout != y700frame::Layout::linear) return false;''')
    # Keep object layout for the I timing callbacks. Drop old global-fence RPCs.
    s = span(s, "    // The GPU's fence rule", "    bool fGpuFences;")
    s = once(s, 'const OSSymbol *fGpuFenceSymbol;', 'const OSSymbol *fGpuFrameSymbol;')
    s = span(s, '    bool gpuFence(', '    const OSSymbol *fDpuVsyncSymbol', '''
    bool waitFrame(const Job &, uint32_t &);
    const OSSymbol *reservedFenceSlots[3]{};
''')
    s = span(s, '    unsigned gpuFence = 1;', '    fDpuVsyncSymbol =', '''
    fGpuFrameSymbol = OSSymbol::withCStringNoCopy(kGpuFrameFunction);
    fGpuFences = fGpuFrameSymbol != nullptr;
''')
    s = span(s, '    OSSafeReleaseNULL(fGpuFenceSymbol);', '    OSSafeReleaseNULL(fGpuWaitSymbol);',
             '    OSSafeReleaseNULL(fGpuFrameSymbol);\n')
    s = once(s, '    OSSafeReleaseNULL(fGpuWaitSymbol);\n', '')
    s = span(s, '    uint64_t submitHoldWatermark =', '    if (waitLock) {')
    s = span(s, '    gopcompose::SwapSync sync{};', '    for (const void *taken : change.taken)', '''
    gopcompose::LayerChange change;
    Job job = fPipe.swapJob(layers, false, 0, fFlipMode, &change);
    erhaiTrace(fTrace, kErhaiTraceSwapProgram, swapID, 0, uint32_t(job.content));
''')
    s = re.sub(r'^ +fSwapSync\..*\n', '', s, flags=re.M)
    s = span(s, '// The newest fence the GPU handed out', 'void NativeGopDisplay::copyThreadMain',
             '#include "Wait.inc"\n\n')
    s = span(s, '        bool answered = false;', '        bool flipped = false;', '''
        uint32_t fence = 0;
        const bool retired = waitFrame(job, fence);
        const bool covered = retired && (job.base || job.overlay);
        erhaiTrace(fTrace, kErhaiTraceFenceDone, uint32_t(job.content), fence,
                   (retired ? 1u : 0u) | (covered ? 2u : 0u) | (fence ? 4u : 0u) | (job.refresh ? 8u : 0u));
''')
    # The old verdict treated an unfenced swap as drawable even after an error.
    s = once(s, 'const bool panelFinished = !fNeedFenced || (job.refresh ? gpuRetired(fNeedFence) : retired);',
             'const bool panelFinished = retired;')
    s = once(s, 'switch (gopcompose::verdict(job, retired,', 'switch (!retired ? gopcompose::Verdict::Unfinished : gopcompose::verdict(job, retired,')
    # A producer can reuse the previous surface. When returning to the boot
    # framebuffer probe that surface again, without waiting on a second frame.
    s = once(s, '''                if (fallback.preserve)
                    compose(fallback.plan, fallback.job, fFlippedSurface, nullptr, gopcompose::Overlay{}, Rect{}, &preserved);''',
             '''                if (fallback.preserve) {
                    auto previous = fallback.job;
                    previous.refresh = true;
                    uint32_t previousFence = 0;
                    if (y700Image(fFlippedSurface).layout == y700frame::Layout::linear &&
                        waitFrame(previous, previousFence))
                        compose(fallback.plan, fallback.job, fFlippedSurface, nullptr, gopcompose::Overlay{}, Rect{}, &preserved);
                }''')
    return s


def panel_rate(s):
    # The copy worker can read the nominal period outside the display work loop.
    s = once(s, '    uint32_t fRefreshHz;', """    uint32_t fRefreshHz;
    uint32_t panelHz() const { return __atomic_load_n(&fRefreshHz, __ATOMIC_ACQUIRE); }
    uint32_t nominalHz() const {
        const uint32_t hz = panelHz();
        return hz ? hz : 60u;
    }""")
    s = once(s, '    fRefreshHz = sm8750dpu::kModes[0].hz;',
             '    __atomic_store_n(&fRefreshHz, sm8750dpu::kModes[0].hz, __ATOMIC_RELEASE);')
    s = once(s, 'display->fRefreshHz ? display->fRefreshHz : 60u', 'display->nominalHz()')
    s = s.replace('(fRefreshHz ? fRefreshHz : 60u)', 'nominalHz()')
    s = once(s, '1000000000ULL / fRefreshHz, &period', '1000000000ULL / panelHz(), &period')
    s = once(s, 'fRefreshHz, fWidthMM, fHeightMM', 'panelHz(), fWidthMM, fHeightMM')
    return s.replace(', fRefreshHz);', ', panelHz());')


def panel(s):
    s = panel_rate(s)
    setter = '    IOReturn set_digital_out_mode(unsigned int, unsigned int) override;'
    s = once(s, setter, setter + '\n#include "ModeBlock.inc"')
    s = '#define Y700_TURNIP_PANEL 1\n' + s
    s = once(s, '        request->format = layout.format;', '''        request->format = layout.format;
        const auto image = y700Image(surface);
        if (image.layout == y700frame::Layout::invalid) return false;
        if (image.tiled()) {
            if (!normalized || geometry || !producerComplete) return false;
            request->format = y700frame::kUbwc;
            request->offset = image.offset;
            request->rowBytes = image.pitch;
            normalized = false;
        }''')
    s = once(s, '    if (plan.tryFlip) {', '''    const bool tiled = y700Image(base).tiled();
    if (tiled && fFlipMode && !scaled && covered && !plan.cursorOnlyFlip)
        plan.tryFlip = true;
    if (plan.tryFlip) {''')
    s = once(s, 'nullptr : base, &request, frameCovered,', 'nullptr : base, &request, tiled ? covered : frameCovered,')
    s = once(s, '    if (fDamageMode && !*flipped', '''    if (tiled && !*flipped) {
        // On completion WindowServer can reuse the preceding surface. Retire
        // its scanout, including any late latch, before dropping our reference.
        Sm8750DpuFlipRequest boot{};
        if (dpuFlip(nullptr, &boot)) {
            setFlippedSurface(nullptr, {});
            fPanel.flipped = false;
            fPanel.cursor = {};
        }
        fPanel.current = false;
        __atomic_store_n(&fUnfinished, true, __ATOMIC_RELEASE);
        return;
    }
    if (fDamageMode && !*flipped''')
    # Mirror the DP worker allocation. The 16 inline jobs would consume
    # 5840 bytes on the kernel stack. Workers stop using them before signalling.
    s = once(s, '    BandWork works[16] = {};', '''
    auto *works = static_cast<BandWork *>(IOMalloc(16 * sizeof(BandWork)));
    if (!works) return true;
    bzero(works, 16 * sizeof(BandWork));''')
    s = once(s, '        aborted |= result.aborted;\n    }',
             '        aborted |= result.aborted;\n    }\n    IOFree(works, 16 * sizeof(BandWork));')
    for arg, short in [('native-gop-display-builtin', 'yg'), ('native-gop-display-flip-lossless', 'yl'),
                       ('sm8750-dpu-flip', 'yf'), ('erhai-backlight', 'y7bl')]:
        s = once(s, f'"{arg}"', f'"{short}"')
    s = once(s, 'using gopcompose::Rect;', '''using gopcompose::Rect;
extern "C" uint32_t y700_setup_timings(void *, void *, const void *);
extern "C" uint32_t y700_active_timing(const void *);
extern "C" IOReturn y700_get_timing_attributes_gated(const void *, uint64_t *, bool);
extern "C" IOReturn y700_set_digital_out_mode(void *, uint32_t, uint32_t);
extern "C" void y700_cursor_register(struct sysctl_oid *);
extern "C" void y700_cursor_layers(void *, const gopcompose::SwapLayers &, uint32_t);
extern "C" bool y700_cursor_flip(void *, void *, Sm8750DpuFlipRequest *, bool,
        const gopcompose::BaseGeometry *, bool, void *, const gopcompose::Overlay *, const Rect *);''')
    s = once(s, 'sysctl_register_oid(&gCopyThreadsOid);', 'y700_cursor_register(&gCopyThreadsOid);')
    s = once(s, '    noteLayers(layers, swapID);', '    y700_cursor_layers(this, layers, swapID);')
    s = once(s, 'const bool flipOk = dpuFlip(', 'const bool flipOk = y700_cursor_flip(this, ')
    s = s.replace('dpuFlip(nullptr, &request)', 'y700_cursor_flip(this, nullptr, &request, false, nullptr, false, nullptr, nullptr, nullptr)')
    s = span(s, 'static bool appendTiming(OSArray *timings', '// IOAV Default RGB')
    s = once(s, 'bool NativeGopDisplay::createDisplayAttributes()\n{',
             'bool NativeGopDisplay::createDisplayAttributes()\n{\n    uint32_t activeTiming = 0;')
    s = span(s, '        const sm8750dpu::Mode *mode = &sm8750dpu::kModes[0];',
             '        // The serial number is the size:', '''        activeTiming = y700_setup_timings(timings, timingColors, this);
        if (!activeTiming) break;
''')
    s = once(s, 'set_digital_out_mode(kColorID, kTimingID)', 'set_digital_out_mode(kColorID, activeTiming)')
    # Verify each private layout assumption of the already staged I timing object.
    offsets = (ROOT/'y700_refresh/gop_refresh.cpp').read_text()
    checks = []
    for name, value, member in re.findall(r'constexpr uintptr_t kOff(\w+) = (0x[\da-f]+)u;.*?// \w+ ([\w.]+)', offsets):
        checks.append(f'    static_assert(__builtin_offsetof(NativeGopDisplay, {member}) == {value});')
    if len(checks) != 12:
        raise ValueError('unrecognized I timing object')
    checks.append('    static_assert(kDisplayWidth == 0x21b0 && kDisplayHeight == 0x21b4);')
    s = span(s, '    uint64_t *words = reinterpret_cast<uint64_t *>(attributes);',
             '// The mode of a color and a timing element', '\n'.join(checks) + '''
    return y700_get_timing_attributes_gated(this, reinterpret_cast<uint64_t *>(attributes), fixed);
}

''')
    start = s.index('IOReturn NativeGopDisplay::set_digital_out_mode(')
    return s[:start] + span(s[start:], '    if (colorID != kColorID)', '// AppleParavirtDisplay: dots per inch',
                           '    return y700_set_digital_out_mode(this, colorID, timingID);\n}\n\n')


if __name__ == '__main__':
    work, upstream = map(Path, sys.argv[1:])
    board_header(work)
    src = (upstream/GOP).read_text().splitlines(keepends=True)
    decl = ''.join(line for line in src if re.match(r'uint(32|64)_t ioSurface(PlaneElementWidth|PlaneElementHeight|CompressionTypeOfPlane|AllocSize)\(', line))
    if decl.count('__asm(') != 4:
        raise ValueError('unexpected IOSurface ABI')
    internal = (ROOT/'y700-macos'/GOP).read_text()
    (work/GOP).write_text(adapt((work/GOP).read_text(), decl))
    body = panel(adapt(internal, decl))
    if os.environ.get('Y700_TM03'):
        import shot
        body = shot.gop(body, work, upstream)
    (work/'Internal.cpp').write_text(body)
