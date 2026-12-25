# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Stage the panel-only v2 readout and the matching Metal PNG utility."""
from pathlib import Path
import shutil
import subprocess as sp

from display import HERE, once


def header(up, out):
    source = (up/'userland/gop-shot/GopShot.h').read_text()
    source = once(once(source, '3392u', '1904u'), '2400u', '3040u')
    (out/'GopShot.h').write_text(source + '''
#define GOP_SHOT_PAYLOAD 23445504u
static inline int y700_raw_valid(const GopShotHeader *r, size_t bytes) {
    return r && bytes == sizeof *r + GOP_SHOT_PAYLOAD && r->version == GOP_SHOT_VERSION &&
        r->width == GOP_SHOT_WIDTH && r->height == GOP_SHOT_HEIGHT && r->format == GOP_SHOT_UBWC &&
        r->source == GOP_SHOT_FLIP && !r->flags;
}
''')


def dpu(s):
    s = once(s, '  if (target.flagsStride) { IOLockUnlock(lock); return kIOReturnUnsupported; }',
             '''  if (__atomic_load_n(&gPanelPaused, __ATOMIC_ACQUIRE) || (target.stride & y700shot::tagged)) {
    IOLockUnlock(lock);
    return kIOReturnNotReadable;
  }''')
    s = once(s, '''  if (cookie) {
    offset = (target.base - smmu::slotIova(unsigned(shown))) +''',
             '''  if (target.flagsStride) {
    if (!cookie || gFlipper.slots.pending >= 0 ||
        !y700shot::locate(target, smmu::slotIova(unsigned(shown)), cookie->memory->getLength(), offset) ||
        !gHw.dpUse(cookie->surface, cookie->memory)) {
      IOLockUnlock(lock);
      return kIOReturnNotReadable;
    }
  }
  if (cookie) {
    if (!target.flagsStride) offset = (target.base - smmu::slotIova(unsigned(shown))) +''')
    s = once(s, 'map, offset, target.stride,', 'map, offset, target.stride | (target.flagsStride ? y700shot::tagged : 0),')
    s = once(s, '  if (temporary) temporary->release();',
             '  if (temporary) temporary->release();\n  if (target.flagsStride) gHw.dpUnuse(cookie->surface);')
    # A pending CTL write can change the scanned slot before the flip
    # counter advances. Sleep also pauses scanout without a new generation.
    s = once(s, '  const bool stable = state == gFlipper.state',
             '''  const bool stable = (!target.flagsStride || (gFlipper.slots.pending < 0 &&
                       !__atomic_load_n(&gPanelPaused, __ATOMIC_ACQUIRE))) && state == gFlipper.state''')
    return '#include "Shot.h"\n' + s


def gop(s, work, up):
    header(up, work)
    s = once(s, '#include "GopShot.h"', '#include "GopShot.h"\n#include "Shot.h"')
    s = once(s, '    uint32_t format = GOP_SHOT_BGRA8;', '#include "Shot.inc"\n    uint32_t format = GOP_SHOT_BGRA8;')
    s = once(s, '    if (flipped) {\n        read.header.flags',
             '''    if (flipped) {
        if (read.header.format == GOP_SHOT_UBWC) return EBUSY;
        read.header.flags''')
    return once(s, 'Root-only native panel scanout debugging', 'Y700 TM03 UBWC root-only native panel readout')


def tool(up, out):
    source = up/'userland/gop-shot'
    out.mkdir()
    header(up, out)
    for name in ('Pixels.h', 'gop-shot.c'):
        shutil.copyfile(source/name, out/name)
    dec = (source/'Decompress.m').read_text()
    dec = once(dec, '    const size_t payload = bytes - sizeof *raw;',
               '''    if (!plain || !plain_bytes || !y700_raw_valid(raw, bytes)) return EPROTO;
    const size_t payload = bytes - sizeof *raw;''')
    dec = once(dec, '        [blit copyFromBuffer:', '        if (!blit) return EIO;\n        [blit copyFromBuffer:')
    dec = once(dec, '        [blit waitForFence:', '        if (!blit) return EIO;\n        [blit waitForFence:')
    (out/'Decompress.m').write_text(dec)
    app = out/'gop-shot'
    sp.run(['/usr/bin/clang', '-O2', '-arch', 'arm64', '-mmacosx-version-min=14.0', '-fobjc-arc',
            '-framework', 'CoreFoundation', '-framework', 'CoreGraphics', '-framework', 'ImageIO',
            '-framework', 'Foundation', '-framework', 'Metal', out/'gop-shot.c', out/'Decompress.m',
            '-o', app], check=True)
    sp.run(['codesign', '--verify', '--strict', app], check=True)
    print('PASS TM03 arm64 gop-shot Metal client and signature')
    return app


def test(up, out):
    tool(up, out)
    sp.run(['/usr/bin/clang++', '-std=c++20', '-Wall', '-Wextra', '-Werror', '-O1',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', up/'drivers/common/include',
            '-I', out, HERE/'test_shot.cpp', '-o', out/'test_shot'], check=True)
    sp.run([out/'test_shot'], check=True)
