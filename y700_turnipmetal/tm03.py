# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""TurnipMetal 03. Build the consumers of GpuFrame and Sm8750Bandwidth after the I comparison."""
import json
import tomllib
from pathlib import Path
import shutil
import subprocess as sp
import struct
import sys

from display import HERE, ROOT, once

BOARD = ROOT/'y700-macos'
UP = ROOT.parent/'turnip-upstream-015'
SOC = UP/'drivers/soc'
COMMON = UP/'drivers/common'
VIDEO = BOARD/'drivers/soc/video'


def run(*args, **kw):
    sp.run(args, check=True, **kw)


def stage(out):
    out.mkdir()
    video = out/'video'
    shutil.copytree(VIDEO, video)
    # Keep the I board, VPU transport and firmware. Both VT hosts use the same layout contract.
    for f in ('VideoZeroCopy.h', 'vt/Sm8750VideoVTContract.h', 'vt/Sm8750VideoVTEncHost.cpp'):
        shutil.copyfile(SOC/'video'/f, video/f)
    enc = video/'vt/Sm8750VideoVTEncHost.cpp'
    # Kernel.framework exposes the cache flags, but its private board_config.h is absent.
    text = once(enc.read_text(), '#include <vm/memory_types.h>',
                'enum { VM_WIMG_MASK=0xff, VM_WIMG_USE_DEFAULT=0x80, VM_WIMG_COPYBACK=2 };')
    text = once(text, 'surface read failed id', 'Y700 TM03 surface read failed id')
    enc.write_text(once(text, '    sm8750_gpu_frame_wait(&frame);', '''    if (sm8750_gpu_frame_wait(&frame) != kIOReturnSuccess) {
      c.memory->complete();
      sm8750video::vtsurface::release(c);
      return false;
    }'''))
    # Keep the complete reply buffer, on the same heap lifetime as the plist.
    decoder = video/'vt/Sm8750VideoVTHost.cpp'
    decoder.write_text(once(decoder.read_text(),
        'Plist *p=new Plist();if(!p){status(c,h,kNoMemory);return;}uint8_t b[4096];',
        '''struct Inventory : Plist { uint8_t reply[4096]; };
  auto *p = new Inventory();
  if (!p) { status(c,h,kNoMemory); return; }
  auto &b = p->reply;'''))
    run(sys.executable, '-B', VIDEO/'video-pin.py', BOARD/'boards/erhai/board.toml',
        BOARD/'pins/vendor-firmware.lock.toml', out/'ErhaiVideoBoard.h')
    run(sys.executable, '-B', BOARD/'drivers/soc/thermal/board-header.py',
        BOARD/'boards/erhai/board.toml', out/'ErhaiThermalConnectors.h')
    for header in ('ErhaiThermalBoard.h', 'Thermistor.h', 'ThermalEnvelope.h', 'PmicAdc.h', 'Scmi.h'):
        assert (SOC/'thermal'/header).read_bytes() == (BOARD/'drivers/soc/thermal'/header).read_bytes()
    return video


def session_fixture(video):
    # Exercise an unsuccessful GPU wait separately from a denied surface lookup.
    source = (SOC/'video/tests/vt_enc_host_session.cpp').read_text()
    start = source.index('void testForeignSurfaceRefused()')
    end = source.index('void testHardwareBusyFallback()', start)
    extra = source[start:end].replace('testForeignSurfaceRefused', 'testWaitFailed')
    extra = once(extra, 'host_stub::gFakeSurface.owner = host_stub::kOtherTask;', 'failWait = true;')
    extra = once(extra, 'host_stub::gRefusals == host_stub::gLookups', 'host_stub::gRefusals == 0')
    source = source[:end] + extra + source[end:]
    source = once(source, 'int sm8750_gpu_frame_wait(GpuFrame *frame)\n{',
                  '''static bool failWait;
int sm8750_gpu_frame_wait(GpuFrame *frame)
{
  if (failWait) return -1;''')
    source = once(source, '  testForeignSurfaceRefused();',
                  '  testForeignSurfaceRefused();\n  testWaitFailed();\n  failWait = false;')
    (video/'tests/vt_enc_host_session.cpp').write_text(source)


def video_tests(out):
    video = stage(out)
    for name in ('direct_host.cpp', 'vt_contract_host.cpp', 'EncHostFixture.h'):
        shutil.copyfile(SOC/'video/tests'/name, video/'tests'/name)
    session_fixture(video)
    stubs = out/'stubs'
    for f in ('IOKit/IOLib.h', 'IOKit/IOService.h', 'IOKit/IOUserClient.h', 'IOKit/IOMemoryDescriptor.h',
              'kern/task.h', 'kern/thread.h', 'kern/clock.h', 'pexpert/pexpert.h'):
        path = stubs/f
        path.parent.mkdir(exist_ok=True, parents=True)
        path.write_text('#include "EncHostFixture.h"\n')
    for name in ('direct_host', 'vt_contract_host', 'vt_enc_host_session'):
        args = []
        if name == 'vt_enc_host_session':
            args = ['-I', stubs, video/'vt/Sm8750VideoVTEncHost.cpp', '-lpthread']
        run('/usr/bin/clang++', '-std=c++17', '-O1', '-Wall', '-Wextra', '-fsanitize=address,undefined',
            '-fno-sanitize-recover=all', '-I', out, '-I', video/'tests', '-I', video, '-I', video/'vt',
            '-I', COMMON/'log', '-I', COMMON/'mdt', '-I', COMMON/'scm', '-I', COMMON/'include',
            '-I', SOC/'gpu', video/'tests'/(name+'.cpp'), *args, '-o', out/name)
        run(out/name)
    print('PASS TM03 GPU wait, wait failure without a read or leaked surface, 4 KiB decode allocation')


def compile_kernel(out, video):
    headers = Path(sp.check_output(['xcrun', '--show-sdk-path'], text=True).strip())/'System/Library/Frameworks/Kernel.framework/Headers'
    flags = ['-target', 'arm64e-apple-macosx26.0', '-std=c++20', '-mkernel', '-fapple-kext',
             '-fno-c++-static-destructors', '-fstack-usage', '-ffreestanding', '-fno-exceptions', '-fno-rtti',
             '-mno-red-zone', '-ffixed-x18', '-fno-jump-tables', '-mgeneral-regs-only', '-fno-builtin',
             '-DKERNEL', '-DKERNEL_BUILD', '-D__APPLE_API_PRIVATE', '-D__APPLE_API_UNSTABLE',
             '-D__APPLE_API_OBSOLETE', '-D__APPLE_API_EVOLVING', '-isystem', headers,
             '-include', ROOT/'y700_dp/KernelTarget.h', '-O2', '-I', HERE, '-I', out, '-I', video,
             '-I', video/'vt', '-I', SOC/'gpu']
    for part in ('log', 'mdt', 'scm', 'include', 'smmu'):
        flags.extend(['-I', COMMON/part])
    for src in (video/'vt/Sm8750VideoVTEncHost.cpp', video/'vt/Sm8750VideoVTHost.cpp'):
        run('/usr/bin/clang++', *flags, '-c', src, '-o', out/(src.stem+'.o'))


def install(out, k):
    from additions import check_calls
    # The pinned upstream build has the private scheduler headers missing from CLT.
    # Keep the board and the entire kext descriptor unchanged, including dependencies.
    thermal = out.parent/'native-kexts/Sm8750Thermal'
    assert tomllib.loads((UP/'boards/erhai/board.toml').read_text())['thermal'] == (
        tomllib.loads((BOARD/'boards/erhai/board.toml').read_text())['thermal'])
    assert (thermal.parent/'Sm8750Thermal.json').read_bytes() == (k/'Sm8750Thermal.json').read_bytes()
    assert (thermal/'objects.json').read_bytes() == (k/'Sm8750Thermal/objects.json').read_bytes()
    shutil.copyfile(thermal/'Sm8750Thermal.o', out/'Sm8750Thermal.o')
    compile_kernel(out, out/'video')
    for module, name, sym in [('Sm8750Video', 'Sm8750VideoVTEncHost', '_sm8750_gpu_frame_wait'),
                              ('Sm8750Video', 'Sm8750VideoVTHost', None),
                              ('Sm8750Thermal', 'Sm8750Thermal', '_sm8750_bandwidth')]:
        obj = out/(name+'.o')
        dest = k/module/obj.name
        assert dest.is_file()
        assert json.loads((dest.parent/'objects.json').read_text()).count('/build/native-kexts/'+module+'/'+obj.name) == 1
        if sym:
            assert sym in sp.check_output(['llvm-nm', '-u', obj], text=True).split()
        else:
            assert b'IOSurfaceAllocSize' in obj.read_bytes()
        if module == 'Sm8750Thermal':
            assert 'arm64e' in sp.check_output(['file', obj], text=True)
            # As in I, one local switch uses a jump table. Check indirect calls separately.
            text = sp.check_output(['llvm-objdump', '-d', obj], text=True)
            assert '\tblraa\t' in text and '\tblr\t' not in text and text.count('\tbr\t') == 1
        else:
            check_calls(obj)
            peak = max(int(x.split('\t')[1]) for x in obj.with_suffix('.su').read_text().splitlines())
            assert peak < 4096, (name, peak)
        assert b'___chkstk_darwin' not in obj.read_bytes()
        shutil.copyfile(obj, dest)
    print('PASS TM03 VT hosts and thermal CPU votes, existing module list')


def model_tests(tmp):
    run('/usr/bin/clang++', '-std=c++20', '-O1', '-Wall', '-Wextra', '-Werror',
        '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', COMMON/'include',
        HERE/'test_bandwidth.cpp', '-o', tmp/'test_bandwidth')
    run(tmp/'test_bandwidth')


def commands(kc, header):
    # Mach-O 64 load commands, including the embedded kext headers.
    magic, = struct.unpack_from('<I', kc, header)
    count, size = struct.unpack_from('<II', kc, header + 16)
    pos = header + 32
    end = pos + size
    assert magic == 0xfeedfacf and end <= len(kc)
    for _ in range(count):
        kind, n = struct.unpack_from('<II', kc, pos)
        assert 8 <= n <= end-pos
        yield kind, pos, n
        pos += n
    assert pos == end


def segments(kc):
    for kind, pos, size in commands(kc, 0):
        if kind != 0x80000035:  # LC_FILESET_ENTRY
            continue
        header, key = struct.unpack_from('<QI', kc, pos+16)
        assert 32 <= key < size
        name = kc[pos+key:pos+size].split(b'\0', 1)[0].decode()
        if not name.startswith('org.erhai.driver.'):
            continue
        for cmd, at, _ in commands(kc, header):
            if cmd != 0x19:  # LC_SEGMENT_64
                continue
            section = kc[at+8:at+24].rstrip(b'\0')
            if section not in (b'__TEXT_EXEC', b'__TEXT'):
                continue
            vm, span, offset, length = struct.unpack_from('<QQQQ', kc, at+24)
            assert offset + length <= len(kc) and length <= span
            yield (name.split('.')[-1], section), (vm, kc[offset:offset+length])


def destinations(code):
    # Direct ARM64 BL and tail calls. Compute the address in the embedded
    # segment's VM space, independent of the candidate's file layout.
    start, data = code
    for i, (word,) in enumerate(struct.iter_unpack('<I', data)):
        if word & 0x7c000000 == 0x14000000:
            yield start + 4*i + 4*((word & 0x1ffffff) - (word & 0x2000000))


def verify(kc):
    parts = dict(segments(kc))
    for module, marker in (('Sm8750Video', b'Y700 TM03 surface read failed id'),
                           ('Sm8750Video', b'IOSurfaceAllocSize'),
                           ('NativeGopDisplay', b'Y700 TM03 UBWC'),
                           ('Sm8750Dpu', b'Y700 TM03 bandwidth:')):
        assert marker in parts[module, b'__TEXT'][1], (module, marker)
    gpu, code = parts['Sm8750Gpu', b'__TEXT_EXEC']
    # Unique relocation-free prefixes of the pinned 0.15.0 exports
    # Sm8750Gpu.o:_sm8750_gpu_frame_wait and Sm8750BandwidthVotes.o:_sm8750_bandwidth.
    wait = bytes.fromhex('7f2303d5ff8301d1f85f02a9f65703a9f44f04a9fd7b05a9fd430191f40300aa135b8052')
    vote = bytes.fromhex('e80300aae903012a228102aa')
    assert code.count(wait) == code.count(vote) == 1
    fence, bandwidth = gpu + code.index(wait), gpu + code.index(vote)
    settle = bandwidth + 0x1c  # next export in the same pinned object
    for module, addr in (('Sm8750Video', fence), ('Sm8750Thermal', bandwidth),
                         ('Sm8750Dpu', bandwidth), ('Sm8750Dpu', settle)):
        assert addr in destinations(parts[module, b'__TEXT_EXEC']), (module, hex(addr))
    print('PASS TM03 VT wait, thermal and DPU bandwidth calls, decode and panel readout in linked KC')
