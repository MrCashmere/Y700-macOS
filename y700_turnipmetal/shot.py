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


def tool(up, out, *, historical=False):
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
    if not historical:
        client = out/'gop-shot.c'
        s = once(client.read_text(), '    GopShotHeader *frame = malloc(size);',
                 '''    if (size <= sizeof(GopShotHeader) || size > GOP_SHOT_MAX_BYTES) return EPROTO;
    const size_t capacity = size;
    GopShotHeader *frame = malloc(capacity);''')
        marker = '    if (!error && size > sizeof *frame && frame->format == GOP_SHOT_UBWC) {'
        s = once(s, marker, '''    if (!error && (size > capacity || size <= sizeof *frame)) error = EPROTO;
''' + marker)
        client.write_text(s)
        # Do not expose a partially initialized result or copy rounded-up
        # backing bytes. The public header describes tightly packed rows.
        dec = once(dec, '    if (!plain || !plain_bytes || !y700_raw_valid(raw, bytes)) return EPROTO;',
                   '''    if (!plain || !plain_bytes) return EPROTO;
    *plain = NULL;
    *plain_bytes = 0;
    if (!y700_raw_valid(raw, bytes)) return EPROTO;''')
        dec = once(dec, '    if (gop_shot_frame_bytes(width, height, plain_bytes))',
                   '''    size_t decoded;
    if (gop_shot_frame_bytes(width, height, &decoded))''')
        dec = once(dec, 'newBufferWithLength:*plain_bytes - sizeof *raw',
                   'newBufferWithLength:decoded - sizeof *raw')
        dec = once(dec, '        GopShotHeader *frame = malloc(*plain_bytes);',
                   '''        const size_t pixels = decoded - sizeof *raw;
        const void *contents = out.contents;
        if (!contents || out.length != pixels) return EIO;
        GopShotHeader *frame = malloc(decoded);''')
        dec = once(dec, 'memcpy(frame + 1, out.contents, out.length);',
                   'memcpy(frame + 1, contents, pixels);\n        *plain_bytes = decoded;')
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
    source = (out/'gop-shot.c').read_text()
    start = source.index('static int read_frame(')
    (out/'ReadFrame.inc').write_text(source[start:source.index('\nint main(', start)])
    sp.run(['/usr/bin/clang', '-std=c11', '-O1', '-Wall', '-Wextra', '-Werror',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', out,
            HERE/'test_shot_client.c', '-o', out/'test_client'], check=True)
    sp.run([out/'test_client'], check=True)
    sp.run(['/usr/bin/clang++', '-std=c++20', '-Wall', '-Wextra', '-Werror', '-O1',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', up/'drivers/common/include',
            '-I', out, HERE/'test_shot.cpp', '-o', out/'test_shot'], check=True)
    sp.run([out/'test_shot'], check=True)
