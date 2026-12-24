# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Prepare I display sources against the v0.15 GPU frame and surface contracts."""
from pathlib import Path
import re
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
GOP = Path("drivers/soc/display/NativeGopDisplay/NativeGopDisplay.cpp")


def once(s, old, new):
    if s.count(old) != 1:
        raise ValueError(f"unexpected GOP source at {old!r}")
    return s.replace(old, new)


def span(s, start, end, replacement=""):
    i = s.index(start)
    j = s.index(end, i + len(start))
    return once(s, s[i:j], replacement)


def adapt(s, declarations):
    s = once(s, '#include "DisplayHold.h"', '#include "Frame.h"')
    s = once(s, 'uint64_t ioSurfacePlaneHeight(', declarations + 'uint64_t ioSurfacePlaneHeight(')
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
                    if (waitFrame(previous, previousFence))
                        compose(fallback.plan, fallback.job, fFlippedSurface, nullptr, gopcompose::Overlay{}, Rect{}, &preserved);
                }''')
    return s


def panel(s):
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
extern "C" void y700_setup_timings(void *, void *, void *, void *);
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
    s = once(s, 'static bool appendTiming(OSArray *timings', 'static bool appendTiming(void *owner, OSArray *timings')
    s = once(s, 'appendTiming(timings, timingColors,', 'appendTiming(this, timings, timingColors,')
    s = once(s, '    ioavTimingSetColorElements(timing, colors);', '    y700_setup_timings(timing, colors, timings, owner);')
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
    src = (upstream/GOP).read_text().splitlines(keepends=True)
    decl = ''.join(line for line in src if re.match(r'uint(32|64)_t ioSurface(PlaneElementWidth|PlaneElementHeight|CompressionTypeOfPlane|AllocSize)\(', line))
    if decl.count('__asm(') != 4:
        raise ValueError('unexpected IOSurface ABI')
    internal = (ROOT/'y700-macos'/GOP).read_text()
    (work/GOP).write_text(adapt((work/GOP).read_text(), decl))
    (work/'Internal.cpp').write_text(panel(adapt(internal, decl)))
