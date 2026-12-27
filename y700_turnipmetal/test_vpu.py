# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026 chenyuhao0628 and contributors.
"""Build the complete I video model against the staged TM03 headers."""
import os
import re
import struct
import subprocess as sp
import tempfile
from pathlib import Path

from board_firmware import VIDEO
from display import HERE, once
import vpu


def link_cases():
    from tm03 import destinations
    body = b'\x1f\x20\x03\xd5\xc0\x03\x5f\xd6'
    pattern = re.compile(re.escape(body))
    linked = struct.pack('<I', 0x94000001) + body
    vpu.check_link(linked, pattern, destinations((0, linked)))
    for code in (b'', body, linked*2, struct.pack('<I', 0x94000002)+body, linked[:-4]+bytes(4)):
        try:
            vpu.check_link(code, pattern, destinations((0, code)))
        except ValueError:
            continue
        raise AssertionError('unused or mismatched failure function accepted')


def native_fixture(out, video):
    source = (video/(VIDEO+'.cpp')).read_text()

    def part(begin, end):
        start = source.index(begin)
        return source[start:source.index(end, start)]

    # Keep the production lease, quarantine, lock and close decisions.
    # The model supplies memory, IRQ and IOKit hooks, never a device.
    (out/'NativeTypes.inc').write_text(part('struct NativeOwner {', 'IOLock *gCoreLock;'))
    attach = source.index('    const int vt = sm8750_video_vt_attach();')
    (out/'NativeOps.inc').write_text(
        'static void reserveBoot() {\n' +
        part('    gBringup.dma.session = true;', '    note("V6 bounded AVC') +
        source[source.rindex('  if (bootArg(', 0, attach):source.index('  note("start: sm8750-video=', attach)] + '}\n' +
        part('NativeOwner *decoder(uint32_t sid)', '}  // namespace') +
        part('extern "C" bool sm8750_video_native_ready(', 'extern "C" int sm8750_video_native_poll(') +
        once(part('struct ZeroCopyPin {', 'extern "C" int sm8750_video_native_drain('),
             '  auto *pin = static_cast<ZeroCopyPin *>(h);',
             '  CHECK(locked && machine->m->sessionPacket && h);\n  auto *pin = static_cast<ZeroCopyPin *>(h);') +
        part('extern "C" int sm8750_video_native_enc_prepare(', 'extern "C" int sm8750_video_native_enc_poll(') +
        part('int coreError()\n{', '}  // namespace') +
        part('extern "C" int sm8750_video_native_close(', '\n}\n') + '\n}\n' +
        part('extern "C" int sm8750_video_native_enc_close(', '\n}\n') + '\n}\n')
    (out/'NativeEvents.inc').write_text(
        part('struct IrisIrq {', 'void irisIrqEnable(') +
        part('extern "C" uint32_t sm8750_video_native_event_seq(', 'extern "C" uint64_t sm8750_video_native_deadline_us(') +
        part('extern "C" int sm8750_video_native_poll(', 'struct ZeroCopyPin {') +
        part('extern "C" int sm8750_video_native_enc_poll(', 'extern "C" int sm8750_video_native_enc_release_output('))


def fixture(out, video):
    native_fixture(out, video)
    src = (video/'tests/bringup_host.cpp').read_text()
    # Only the runtime cases answer session commands. The original silent peer is still the default.
    src = once(src, 'struct Model {', '''#include <functional>
struct Model {
  std::function<void(uint32_t, const uint32_t *)> sessionPacket;''')
    src = once(src, '        fw.packetIds.push_back(p[5]);', '''        fw.packetIds.push_back(p[5]);
        if (sessionPacket && msg[1]) sessionPacket(msg[1], p);''')
    src = once(src, '  std::string scmFail;', '''  bool noMeta = false;
  unsigned atRead = 0;
  void (*duringRead)() = nullptr;
  std::string scmFail;''')
    src = once(src, '    if (f.noFile) return 2;', '''    if (f.duringRead) f.duringRead();
    if (f.atRead == 1) f.tlbStuck = true;
    if (f.atRead == 2) f.releaseSmrStuck = true;
    if (f.atRead == 3) R(kIris + kWrapperIntrStatus) = 8;
    if (f.atRead == 4) R(kSmmu + (128+80)*4096 + vsmmu::kFsr) |= 2;
    if (f.atRead == 5) f.cpuLpiStuck = true;
    if (f.noFile) return 2;''')
    src = once(src, '    meta.assign(bytes, 0xee);',
               '    if (f.noMeta) return nullptr;\n    meta.assign(bytes, 0xee);')
    src = once(src, 'int main()\n{', '#include "test_vpu.inc"\nint main()\n{')
    src = once(src, '  testNativeQuarantine();', '  testNativeQuarantine();\n  testPrePas();\n  nativeTest::run();')
    # Public tests need no local firmware. The separate Project invocation
    # must fail if the supplied file cannot be opened.
    src = once(src, '  testRealFirmware();', '  if (std::getenv("VIDEO_HOST_FW")) testRealFirmware();')
    src = once(src, '  FILE *f = std::fopen(path, "rb");', '  FILE *f = std::fopen(path, "rb");\n  CHECK(f);')
    (out/'bringup.cpp').write_text(src)


def build(out, video, common, sanitizer='address,undefined'):
    link_cases()
    fixture(out, video)
    flags = ['-O1', '-Wall', '-Wextra', '-Werror', '-fsanitize='+sanitizer,
             '-fno-sanitize-recover=all', '-I', common/'mdt']
    obj = out/'QcomMdt.o'
    sp.run(['/usr/bin/clang', *flags, '-c', common/'mdt/QcomMdt.c', '-o', obj], check=True)
    sp.run(['/usr/bin/clang++', '-std=c++20', *flags, '-I', out, '-I', video,
            '-I', common/'scm', '-I', common/'include', '-I', HERE,
            out/'bringup.cpp', obj, '-o', out/'bringup'], check=True)


def run(out, firmware=None):
    env = {k: v for k, v in os.environ.items() if k not in ('VIDEO_HOST_FW', 'VIDEO_HOST_ECHO')}
    if firmware is not None:
        if not firmware.is_file() or firmware.resolve() != firmware:
            raise ValueError('missing or indirect VPU test input')
        env['VIDEO_HOST_FW'] = str(firmware)
    sp.run([out/'bringup'], check=True, env=env, timeout=90)


if __name__ == '__main__':
    import tm03
    with tempfile.TemporaryDirectory() as temp:
        folder = Path(temp)/'tm03'
        build(folder, tm03.stage(folder), tm03.COMMON)
        run(folder)
