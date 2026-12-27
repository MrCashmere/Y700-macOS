# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""TurnipMetal 03. Build the consumers of GpuFrame and Sm8750Bandwidth after the I comparison."""
import json
import tomllib
from pathlib import Path
import shutil
import subprocess as sp
import struct
import sys
import tempfile

from display import HERE, ROOT, once, span
import thermal
import vpu
import board_firmware
import sensor_list

BOARD = ROOT/'y700-macos'
UP = ROOT.parent/'turnip-upstream-015'
SOC = UP/'drivers/soc'
COMMON = UP/'drivers/common'
VIDEO = BOARD/'drivers/soc/video'


def run(*args, **kw):
    sp.run(args, check=True, **kw)


def video_header(out):
    # The generator reopens both inputs. Only give it the checked snapshot.
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        root = Path(tmp).resolve()
        board, lock = 'boards/erhai/board.toml', 'pins/vendor-firmware.lock.toml'
        for name in (board, lock):
            (root/name).parent.mkdir(parents=True)
            (root/name).write_bytes(board_firmware.direct(BOARD/name).read_bytes())
        board_firmware.video_pin(root)
        run(sys.executable, '-B', VIDEO/'video-pin.py', root/board, root/lock, out/'ErhaiVideoBoard.h')


def stage_video(out):
    out.mkdir()
    video = out/'video'
    shutil.copytree(VIDEO, video)
    # Keep the I board, VPU transport and firmware. Both VT hosts use the same layout contract.
    for f in ('VideoZeroCopy.h', 'vt/Sm8750VideoVTContract.h', 'vt/Sm8750VideoVTEncHost.cpp'):
        shutil.copyfile(SOC/'video'/f, video/f)
    # Only the TM03 decoder and its host models read this staged contract.
    run('git', 'apply', '--no-index', '--whitespace=error', HERE/'open_gop.patch', cwd=video)
    vt = video/'vt'
    caller = vt/'Sm8750VideoVTCallerSurface.h'
    body = span(caller.read_text(), 'inline void lock(Caller &c,', 'inline void release(Caller &c)', '''inline bool lock(Caller &c, uint32_t options)
{
  if (!c.surface || c.locked || deviceLockSurface(c.surface, options) != kIOReturnSuccess) return false;
  c.lockOptions = options;
  c.locked = true;
  return true;
}

inline bool unlock(Caller &c)
{
  if (!c.locked) return false;
  c.locked = false;
  return deviceUnlockSurface(c.surface, c.lockOptions) == kIOReturnSuccess;
}

''')
    caller.write_text(body)
    enc = vt/'Sm8750VideoVTEncHost.cpp'
    shutil.copyfile(HERE/'VideoWait.inc', vt/'VideoWait.inc')
    # Kernel.framework exposes the cache flags, but its private board_config.h is absent.
    text = once(enc.read_text(), '#include <vm/memory_types.h>',
                'enum { VM_WIMG_MASK=0xff, VM_WIMG_USE_DEFAULT=0x80, VM_WIMG_COPYBACK=2 };')
    text = once(text, 'surface read failed id', 'Y700 TM03 surface read failed id')
    text = once(text, 'bool readSurfaceIntoRaw(', '#include "VideoWait.inc"\n\nbool readSurfaceIntoRaw(')
    text = span(text, '    GpuFrame frame{{c.surface,', '#ifdef KERNEL', '''    if (!y700WaitInput(s, c.surface) ||
        !sm8750video::vtsurface::lock(c, sm8750video::vtsurface::kLockReadOnly)) {
      if (s->surfaceDiagLogs < 4) {
        ++s->surfaceDiagLogs;
        IOLog("Y700 TM03 GPU wait or input lock failed\\n");
      }
      c.memory->complete();
      sm8750video::vtsurface::release(c);
      return false;
    }
''')
    text = once(text, '    sm8750video::vtsurface::unlock(c);\n    c.memory->complete();',
                '''    if (!sm8750video::vtsurface::unlock(c)) ok = false;
    if (c.memory->complete() != kIOReturnSuccess) ok = false;''')
    enc.write_text(once(text, '        if (!copied) {', '        if (!copied || !y700Encoding(s)) {'))
    # Keep the complete reply buffer, on the same heap lifetime as the plist.
    decoder = video/'vt/Sm8750VideoVTHost.cpp'
    text = decoder.read_text()
    for arg in ('c', 't.surface'):
        text = once(text, f'  sm8750video::vtsurface::lock({arg},sm8750video::vtsurface::kLockWrite);\n  bool ok=copyToDescriptor',
                    f'''  if (!sm8750video::vtsurface::lock({arg},sm8750video::vtsurface::kLockWrite)) {{
    {arg}.memory->complete();
    failure(s,62,kBadData);
    return false;
  }}
  bool ok=copyToDescriptor''')
        text = once(text, f'  sm8750video::vtsurface::unlock({arg});\n  const IOReturn completed',
                    f'  if (!sm8750video::vtsurface::unlock({arg})) ok=false;\n  const IOReturn completed')
    text = once(text, '              sm8750video::vtsurface::lock(c,sm8750video::vtsurface::kLockWrite);',
                '''              if (!sm8750video::vtsurface::lock(c,sm8750video::vtsurface::kLockWrite)) {
                sm8750video::vtsurface::release(c);
                failure(s,70,kBadData);break;
              }''')
    text = once(text, 'if(refusal)sm8750video::vtsurface::unlock(c);',
                '''if(refusal && !sm8750video::vtsurface::unlock(c)){
                sm8750video::vtsurface::release(c);
                failure(s,70,kBadData);break;
              }''')
    text = once(text, '''            sm8750video::vtsurface::release(zr.surface);
            zr={};
            if(released){failure(s,74,released);break;}
            ++s->zcFrames;''', '''            const bool unlocked=sm8750video::vtsurface::unlock(zr.surface);
            sm8750video::vtsurface::release(zr.surface);
            zr={};
            if(released){failure(s,74,released);break;}
            if(!unlocked){
              IOLog("Y700 TM03 zero-copy unlock failed\\n");
              failure(s,62,kBadData);break;
            }
            ++s->zcFrames;''')
    decoder.write_text(once(text,
        'Plist *p=new Plist();if(!p){status(c,h,kNoMemory);return;}uint8_t b[4096];',
        '''struct Inventory : Plist { uint8_t reply[4096]; };
  auto *p = new Inventory();
  if (!p) { status(c,h,kNoMemory); return; }
  auto &b = p->reply;'''))
    video_header(out)
    # The v0.15 shared tree predates the joint camera/video declaration.
    # All video consumers already search the generated board directory.
    vote = board_firmware.direct(BOARD/'drivers/common/include/Sm8750RpmhVote.h')
    shutil.copyfile(vote, out/vote.name)
    vpu.stage(video)
    return video


def stage(out):
    video = stage_video(out)
    for tree in (BOARD, UP):
        pin = tomllib.loads((tree/'pins/kernel.lock.toml').read_text())['xnu']['commit']
        if pin != 'ac9718fb1af618d5ce8678d0dc6e8a58f252216f':
            raise ValueError('recheck the thermal callback ABI for this XNU version')
    thermal.stage(out, UP)
    for header in ('ErhaiThermalBoard.h', 'Thermistor.h', 'ThermalEnvelope.h', 'PmicAdc.h', 'Scmi.h'):
        assert (SOC/'thermal'/header).read_bytes() == (BOARD/'drivers/soc/thermal'/header).read_bytes()
    return video


def session_fixture(video):
    # Drive the real session and worker with one failure at a time.
    fixture = video/'tests/EncHostFixture.h'
    stubs = once(fixture.read_text(), '#include <chrono>', '''#include <chrono>
#include <atomic>
constexpr int kIOReturnTimeout = -2;
inline void nanoseconds_to_absolutetime(uint64_t ns, uint64_t *t) { *t = ns; }
enum class Fault { none, gpu, timeout, cancel, lock, unlock, complete };
inline Fault fault;
inline unsigned aborted, prepared, completed, mapped;
inline std::atomic<unsigned> waits;''')
    stubs = once(stubs, 'IOReturn prepare(IOOptionBits = 0) {', 'IOReturn prepare(IOOptionBits = 0) { ++prepared;')
    stubs = once(stubs, 'IOReturn complete(IOOptionBits = 0) {',
                 'IOReturn complete(IOOptionBits = 0) { ++completed; if (fault==Fault::complete) return -1;')
    fixture.write_text(once(stubs, '    auto *m = new IOMemoryMap();', '    ++mapped; auto *m = new IOMemoryMap();'))
    surface = video/'tests/vt_surface_host.cpp'
    decoder = (video/'vt/Sm8750VideoVTHost.cpp').read_text()
    # Exercise the real dsts buffer and dfrm admission against the pinned wire fixtures.
    contract = video/'tests/vt_contract_host.cpp'
    (contract.parent/'VTStart.inc').write_text(
        decoder[decoder.index('constexpr int kBadData ='):decoder.index('Session *find(Client *c,')] +
        decoder[decoder.index('bool send(Client *c,'):decoder.index('bool status(Client *c,')] +
        decoder[decoder.index('bool descriptor(Client *c,'):decoder.index('void inventory(Client *c,')])
    shutil.copyfile(HERE/'media_tests/test_start.inc', contract.parent/'test_start.inc')
    contract.write_text(once(contract.read_text(), 'int main() {',
                             '#include "test_start.inc"\nint main() {\n  start_test::run();'))
    begin = decoder.index('bool copyFrame(Session *s,')
    end = decoder.index('uint64_t nowUs()', begin)
    (surface.parent/'DecodeCopies.inc').write_text(decoder[begin:end])
    begin = decoder.index('            const int released=', decoder.index('          if(zr.direct){'))
    end = decoder.index('          }else{', begin)
    (surface.parent/'DecodeDirect.inc').write_text(decoder[begin:end])
    shutil.copyfile(HERE/'test_decode_access.inc', surface.parent/'test_decode_access.inc')
    stubs = once(surface.read_text(), '{ ++locks; lockOptions', '{ if (fault==Fault::lock) return -1; ++locks; lockOptions')
    stubs = once(stubs, '++unlocks; unlockOptions', '++unlocks; if (fault==Fault::unlock) return -1; unlockOptions')
    stubs = once(stubs, 'int main() {', '#include "test_decode_access.inc"\nint main() {')
    stubs = once(stubs, '  callerTest();', '  callerTest();\n  decode_test::run();')
    surface.write_text(once(stubs, '  lock(c, kLockWrite);', '''  fault = Fault::lock;
  assert(!lock(c,kLockWrite) && !c.locked);
  assert(!unlock(c) && !locks && !unlocks);
  fault = Fault::none;
  lock(c, kLockWrite);'''))
    source = (SOC/'video/tests/vt_enc_host_session.cpp').read_text()
    source = once(source, '  ++host_stub::gLocks;', '  if (fault==Fault::lock) return -1;\n  ++host_stub::gLocks;')
    source = once(source, '  ++host_stub::gUnlocks;', '  ++host_stub::gUnlocks;\n  if (fault==Fault::unlock) return -1;')
    source = once(source, 'if (session == host_stub::gActiveSid && index < 4) host_stub::gRawBusy[index] = false;',
                  'if (session == host_stub::gActiveSid && index < 4) { ++aborted; host_stub::gRawBusy[index] = false; }')
    source = once(source, '  assert(object && frame->deadline == UINT64_MAX);', '''  uint64_t now;
  clock_get_uptime(&now);
  assert(object && frame->deadline && frame->deadline <= now + 20000000);
  ++waits;
  if (fault == Fault::gpu) return -1;
  if (fault == Fault::timeout || fault == Fault::cancel) {
    if (frame->deadline > now)
      std::this_thread::sleep_for(std::chrono::nanoseconds(frame->deadline - now));
    return kIOReturnTimeout;
  }
  if (waits == 1) return kIOReturnTimeout; // retry a transient timeout on the ordinary path''')
    start = source.index('void testForeignSurfaceRefused()')
    end = source.index('void testHardwareBusyFallback()', start)
    extra = source[start:end].replace('testForeignSurfaceRefused()', 'testFault(Fault kind)')
    extra = once(extra, 'host_stub::gFakeSurface.owner = host_stub::kOtherTask;', '''fault = kind;
  aborted = prepared = completed = mapped = waits = 0;''')
    extra = once(extra, 'host_stub::gRefusals == host_stub::gLookups', 'host_stub::gRefusals == 0')
    extra = once(extra, '  while (!err &&', '''  if (kind == Fault::cancel) {
    while (!waits && std::chrono::steady_clock::now() < lim) std::this_thread::yield();
    assert(waits);
  }
  while (kind != Fault::cancel && !err &&''')
    extra = once(extra, 'assert(err == -12909);', 'assert(kind == Fault::cancel || err == -12909);')
    extra = once(extra, 'host_stub::gLocks == 0 && host_stub::gHeld == 0);', '''host_stub::gHeld == 0);
  const unsigned copied = kind==Fault::unlock || kind==Fault::complete;
  assert(host_stub::gLocks == copied && host_stub::gUnlocks == copied && mapped == copied);
  assert(prepared==1 && completed==1 && aborted==1);
  if (kind == Fault::timeout) assert(waits >= 2 && waits <= 46);
  if (kind == Fault::cancel) assert(waits < 8);
  fault = Fault::none;''')
    source = source[:end] + extra + source[end:]
    source = once(source, '  testForeignSurfaceRefused();', '''  testForeignSurfaceRefused();
  for (auto f : {Fault::gpu,Fault::timeout,Fault::cancel,Fault::lock,Fault::unlock,Fault::complete})
    testFault(f);
  puts("PASS bounded VT wait, teardown, lock, unlock and completion errors, RAW slot returned");''')
    (video/'tests/vt_enc_host_session.cpp').write_text(source)


def video_tests(out):
    import test_vpu
    video = stage(out)
    test_vpu.build(out, video, COMMON)
    test_vpu.run(out)
    for name in ('direct_host.cpp', 'vt_contract_host.cpp', 'EncHostFixture.h'):
        shutil.copyfile(SOC/'video/tests'/name, video/'tests'/name)
    session_fixture(video)
    stubs = out/'stubs'
    for f in ('IOKit/IOLib.h', 'IOKit/IOService.h', 'IOKit/IOUserClient.h', 'IOKit/IOMemoryDescriptor.h',
              'kern/task.h', 'kern/thread.h', 'kern/clock.h', 'pexpert/pexpert.h'):
        path = stubs/f
        path.parent.mkdir(exist_ok=True, parents=True)
        path.write_text('#include "EncHostFixture.h"\n')
    for name in ('direct_host', 'vt_contract_host', 'vt_surface_host', 'vt_enc_host_session'):
        args = []
        if name == 'vt_surface_host':
            args = ['-I', stubs]
        if name == 'vt_enc_host_session':
            args = ['-I', stubs, video/'vt/Sm8750VideoVTEncHost.cpp', '-lpthread']
        run('/usr/bin/clang++', '-std=c++17', '-O1', '-Wall', '-Wextra', '-fsanitize=address,undefined',
            '-fno-sanitize-recover=all', '-I', out, '-I', video/'tests', '-I', video, '-I', video/'vt',
            '-I', COMMON/'log', '-I', COMMON/'mdt', '-I', COMMON/'scm', '-I', COMMON/'include',
            '-I', SOC/'gpu', video/'tests'/(name+'.cpp'), *args, '-o', out/name)
        run(out/name)
    print('PASS TM03 GPU wait, wait failure without a read or leaked surface, 4 KiB decode allocation')


def kernel_flags(out, video):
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
    return flags


def compile_core(out, video):
    obj = out/(vpu.VIDEO+'.o')
    run('/usr/bin/clang++', *kernel_flags(out, video), '-c', video/(vpu.VIDEO+'.cpp'), '-o', obj)
    return obj


def compile_kernel(out, video):
    flags = kernel_flags(out, video)
    compile_core(out, video)
    src = out/'thermal'/(thermal.MODULE+'.cpp')
    run('/usr/bin/clang++', *flags, '-c', src, '-o', out/(src.stem+'.o'))
    for src in (video/'vt/Sm8750VideoVTEncHost.cpp', video/'vt/Sm8750VideoVTHost.cpp'):
        run('/usr/bin/clang++', *flags, '-c', src, '-o', out/(src.stem+'.o'))


def install(out, k):
    from additions import check_calls
    import test_vpu
    # Keep the upstream object as an ABI witness only.
    original = out.parent/'native-kexts'/thermal.MODULE
    assert tomllib.loads((UP/'boards/erhai/board.toml').read_text())['thermal'] == (
        tomllib.loads((BOARD/'boards/erhai/board.toml').read_text())['thermal'])
    assert (original.parent/'Sm8750Thermal.json').read_bytes() == (k/'Sm8750Thermal.json').read_bytes()
    assert (original/'objects.json').read_bytes() == (k/'Sm8750Thermal/objects.json').read_bytes()
    test_vpu.run(out, board_firmware.video_file(out.parent/'desktop', BOARD))
    compile_kernel(out, out/'video')
    replacements = []
    for module, name, sym in [(vpu.VIDEO, vpu.VIDEO, None),
                              ('Sm8750Video', 'Sm8750VideoVTEncHost', '_sm8750_gpu_frame_wait'),
                              ('Sm8750Video', 'Sm8750VideoVTHost', None),
                              ('Sm8750Thermal', 'Sm8750Thermal', '_sm8750_bandwidth')]:
        obj = out/(name+'.o')
        dest = k/module/obj.name
        assert dest.is_file()
        assert json.loads((dest.parent/'objects.json').read_text()).count('/build/native-kexts/'+module+'/'+obj.name) == 1
        if name == vpu.VIDEO:
            vpu.check_object(obj, dest)
        elif sym:
            assert sym in sp.check_output(['llvm-nm', '-u', obj], text=True).split()
        else:
            assert b'IOSurfaceAllocSize' in obj.read_bytes()
        if module == 'Sm8750Thermal':
            assert 'arm64e' in sp.check_output(['file', obj], text=True)
            thermal.check_object(obj, original/obj.name)
        check_calls(obj)
        peak = max(int(x.split('\t')[1]) for x in obj.with_suffix('.su').read_text().splitlines())
        assert peak < 4096, (name, peak)
        assert b'___chkstk_darwin' not in obj.read_bytes()
        replacements.append((obj, dest))
    import power_telemetry
    power_telemetry.install_updates(k.parent, k)
    sensor_list.install(out/'sensor-loader', k)
    for obj, dest in replacements:
        shutil.copyfile(obj, dest)
    print('PASS TM03 VPU core, VT hosts, source-built elden thermal service and CPU votes, existing module list')


def model_tests(tmp):
    import test_thermal
    test_thermal.model(tmp/'tm03')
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


def segments(kc, *, include_kernel=False):
    seen = set()
    owners = set()
    for kind, pos, size in commands(kc, 0):
        if kind != 0x80000035:  # LC_FILESET_ENTRY
            continue
        header, key = struct.unpack_from('<QI', kc, pos+16)
        assert 32 <= key < size
        raw, terminator, _ = kc[pos+key:pos+size].partition(b'\0')
        if not terminator:
            raise ValueError('unterminated kernel collection bundle identifier')
        name = raw.decode()
        kernel = name == 'com.apple.kernel'
        if not name.startswith('org.erhai.driver.') and not (include_kernel and kernel):
            continue
        if name in owners:
            raise ValueError('duplicate kernel collection owner: '+name)
        owners.add(name)
        for cmd, at, _ in commands(kc, header):
            if cmd != 0x19:  # LC_SEGMENT_64
                continue
            section = kc[at+8:at+24].rstrip(b'\0')
            gpu_constants = name == 'org.erhai.driver.'+board_firmware.GPU and section == b'__DATA_CONST'
            if not gpu_constants and section not in (b'__TEXT_EXEC', b'__TEXT'):
                continue
            vm, span, offset, length = struct.unpack_from('<QQQQ', kc, at+24)
            assert offset + length <= len(kc) and length <= span
            owner = (name.removeprefix('org.erhai.driver.'), section)
            if owner in seen:
                raise ValueError('duplicate kernel collection segment: '+name)
            seen.add(owner)
            yield owner, (vm, kc[offset:offset+length])


def destinations(code):
    # Direct ARM64 BL and tail calls. Compute the address in the embedded
    # segment's VM space, independent of the candidate's file layout.
    start, data = code
    for i, (word,) in enumerate(struct.iter_unpack('<I', data)):
        if word & 0x7c000000 == 0x14000000:
            yield start + 4*i + 4*((word & 0x1ffffff) - (word & 0x2000000))


def verify(kc, archive=None, *, video_core=None):
    parts = dict(segments(kc))
    # The I firmware prefix patch retains the parked, non-IBS H4 transport.
    bt = parts['Sm8750Bluetooth', b'__TEXT'][1]
    for marker in (b'fixed 3200000, IBS disabled', b'system sleep: UART parked at',
                   b'system wake: UART restored at', b'bt-path1: H4 stats'):
        if marker not in bt:
            raise ValueError('unexpected I Bluetooth transport in TM03')
    thermal.verify(parts[thermal.MODULE, b'__TEXT'][1], archive)
    if not thermal.historical(archive):
        sensor_list.verify(parts[sensor_list.MODULE, b'__TEXT'][1])
        if video_core is None:
            # Standalone readback has no original build directory. Recreate
            # only this object with the same public staging and toolchain.
            with tempfile.TemporaryDirectory() as folder:
                out = Path(folder)/'tm03'
                pattern = vpu.signature(compile_core(out, stage_video(out)))
        else:
            pattern = vpu.signature(video_core)
        code = parts[vpu.VIDEO, b'__TEXT_EXEC'][1]
        vpu.check_link(code, pattern, destinations((0, code)))
        print('PASS staged VPU failure function and direct branch in video __TEXT_EXEC')
    for module, marker in (('Sm8750Video', b'Y700 TM03 surface read failed id'),
                           ('Sm8750Video', b'Y700 TM03 GPU wait or input lock failed'),
                           ('Sm8750Video', b'Y700 TM03 zero-copy unlock failed'),
                           ('Sm8750Dp', b'DP single-pipe release unconfirmed'),
                           ('Sm8750Dp', b'DP latch readback mismatch'),
                           ('Sm8750Dp', b'DP IOSurface retirement failed, retrying before reuse'),
                           ('Sm8750Video', b'IOSurfaceAllocSize'),
                           ('NativeGopDisplay', b'Y700 TM03 UBWC'),
                           ('Sm8750Dpu', b'Y700 UBWC panel status unavailable'),
                           ('Sm8750Dpu', b'Y700 TM03 dual refresh unconfirmed'),
                           ('Sm8750Dpu', b'Y700 DPU: SMMU route changed since survey'),
                           ('Sm8750Dpu', b'DP bank restore unconfirmed'),
                           ('Sm8750Dpu', b'DP copy pool cleanup pending after failed install'),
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
