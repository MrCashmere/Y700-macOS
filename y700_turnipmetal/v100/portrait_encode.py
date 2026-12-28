# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""FC encoder geometry, independent of tablet orientation; leave plane/arena policy untouched."""
from pathlib import Path

HERE = Path(__file__).resolve().parent


def once(body, a, b):
    if body.count(a) != 1:
        raise ValueError('unexpected pinned FC encoder source: ' + a[:60])
    return body.replace(a, b)


def apply(video):
    # Same active DCI 4K rectangle in either orientation, NOT the upstream
    # 8K envelope. Do not sort the dimensions used to size/copy actual planes.
    p = video / 'VideoEncGeometry.h'
    body = once(p.read_text(), 'static constexpr uint32_t kMaxWidth = 4096, kMaxHeight = 2160;',
                '''static constexpr uint32_t kLongSide = 4096, kShortSide = 2160;
  static constexpr bool supportsFrame(uint32_t w, uint32_t h) {
    return w >= kMinWidth && h >= kMinHeight && !((w | h) & 1u) &&
           w <= kLongSide && h <= kLongSide && (w <= kShortSide || h <= kShortSide);
  }''')
    body = once(body, 'w < kMinWidth || h < kMinHeight || w > kMaxWidth || h > kMaxHeight || ((w | h) & 1)',
                '!supportsFrame(w, h)')
    p.write_text(body)
    p = video / 'vt/Sm8750VideoVTEncoder.h'
    body = once(p.read_text(), '''width >= session::EncGeometry::kMinWidth && height >= session::EncGeometry::kMinHeight &&
         width <= session::EncGeometry::kMaxWidth && height <= session::EncGeometry::kMaxHeight &&
         !((width | height) & 1u)''', 'session::EncGeometry::supportsFrame(width, height)')
    p.write_text(body)
    p = video / 'vt/Sm8750VideoVTEncHost.cpp'
    body = once(p.read_text(), '''w < int32_t(sm8750video::session::EncGeometry::kMinWidth) ||
        ht < int32_t(sm8750video::session::EncGeometry::kMinHeight) ||
        w > int32_t(sm8750video::session::EncGeometry::kMaxWidth) ||
        ht > int32_t(sm8750video::session::EncGeometry::kMaxHeight) || ((w | ht) & 1)''',
                '!sm8750video::session::EncGeometry::supportsFrame(uint32_t(w), uint32_t(ht))')
    p.write_text(body)


def tests(video):
    # Embed the exact same portable check in the historical and new fixtures.
    p = video / 'tests/vt_enc_host_session.cpp'
    body = once(p.read_text(), 'int main()\n{', (HERE/'portrait-encode.inc').read_text() +
                '\nint main()\n{\n  if (const int rc = testFcEncodeOrientation()) return rc;')
    p.write_text(body)
