# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Compile the optional Y700 touch pair after the pinned I comparison."""
import argparse
from collections import Counter
import json
import os
from pathlib import Path
import re
import shutil
import subprocess as sp
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
DRIVERS = ROOT/'y700-macos/drivers'
TOUCH = DRIVERS/'board/erhai/touch'
NATIVE = ROOT/'y700_native'
sys.path.insert(0, str(ROOT))
from y700_ci import elden

FIRMWARE = bytes.fromhex('3524108c1ca287341828c287f3470220bfc78df3f0dba96507a4b2f03492ec40')
BRIDGE = ('contacts', 'deliver', 'rotation', 'device', 'penBusy')
VARIANTS = {'burst': ('-DY700_TOUCH_DMA_BURST', b'Y700TouchDmaBurstBytes'),
            'gpio': ('-DY700_TOUCH_GPIO_CONTROL', b'Y700TouchGpioControl')}


def touch_flags():
    variant = os.environ.get('Y700_TOUCH_VARIANT')
    return [VARIANTS[variant][0]] if variant is not None else []


def require(condition, message):
    if not condition:
        raise ValueError(message)


def replace(text, before, after):
    require(text.count(before) == 1, f'expected one occurrence of {before}')
    return text.replace(before, after)


def span(text, first, end):
    begin = text.index(first)
    return text[begin:text.index(end, begin)]


def stage(work):
    data = elden.read('patches/v0.15.0-elden/03-touch-pen-vkbd.patch')
    files = {}
    for part in data.decode().split('diff --git a/drivers/board/erhai/touch/')[1:]:
        name = part.split()[0]
        files[name] = ''.join(line[1:] for line in part.splitlines(True)
                              if line.startswith('+') and not line.startswith('+++ '))
    d = work/'drivers/board/erhai/touch'
    shutil.copytree(TOUCH, d)
    (work/'drivers/common').symlink_to(DRIVERS/'common', target_is_directory=True)
    for name in ('GeniSpi.h', 'TouchDmaSmmu.h', 'tests/geni_spi_host.cpp', 'tests/touch_dma_host.cpp'):
        (d/name).write_text(files[name])
    # Idle status alone cannot certify that both DMA channels reset.
    # Require fresh completion bits before the lifecycle can unpin buffers.
    spi = files['GeniSpi.h']
    for side in ('Tx', 'Rx'):
        reset = f'    wr(kDma{side}FsmRst, 1u);'
        spi = replace(spi, reset, f'    wr(kDma{side}IrqClr, kDmaResetDone);\n' + reset)
        poll = f'    while (!(rd(kDma{side}IrqStat) & kDmaResetDone) && (nowUs() - t{side} < timeoutUs)) delayUs(1u);'
        spi = replace(spi, poll, poll + f'\n    const bool reset{side} = (rd(kDma{side}IrqStat) & kDmaResetDone) != 0;')
    spi = replace(spi, '    return !(rd(kGeniStatus) & kMCmdActive) &&',
                  '    return resetTx && resetRx && !(rd(kGeniStatus) & kMCmdActive) &&')
    # A reset performed inside the transport is the terminal stop on error.
    # A successful pre-configuration reset instead starts a new session.
    spi = replace(spi, 'struct DmaDiag {', '''struct DmaDiag {
    enum class Reset { none, confirmed, failed } reset = Reset::none;''')
    spi = replace(spi, 'const ClockChoice &clk, uint32_t fifoDepth) {',
                  'const ClockChoice &clk, uint32_t fifoDepth, DmaDiag *error = nullptr) {')
    spi = replace(spi, 'if (!dmaQuiesce(rd, wr, nowUs, delayUs)) return false;', '''if (!dmaQuiesce(rd, wr, nowUs, delayUs)) {
            if (error) error->reset = DmaDiag::Reset::failed;
            return false;
        }''')
    stop = '(void)dmaQuiesce(rd, wr, nowUs, delayUs);'
    require(spi.count(stop) == 2, 'DMA transfer reset exits')
    spi = spi.replace(stop, 'diag.reset = dmaQuiesce(rd, wr, nowUs, delayUs) ? DmaDiag::Reset::confirmed : DmaDiag::Reset::failed;')
    (d/'GeniSpi.h').write_text(spi)
    # Use the vendor SE-DMA transport without its different HID classes,
    # virtual keyboard, FIFO-only fallback or runtime probing modes.
    unit = files['Nt36536.cpp']
    fields = span(unit, '    IOMemoryMap *geniGccMap', '    uint32_t fixedRotate')
    fields = replace(fields, '    bool geniRequested = true, geniActive = false, geniFallback = false;\n', '')
    fields = replace(fields, '    uint32_t dmaBootArg = 0, dmaRequestedHz = 0;\n', '')
    transport = (fields
                 + span(unit, '    static uint32_t mmioRd(', '    // ARMv8 Device-')
                 + span(unit, '    // Qualcomm trapped', '    void configureGeniPins(')
                 + span(unit, '    void configureGeniDmaPins(', '    void geniPublishMode(')
                 + span(unit, '    bool dmaMapMmio(', '    bool dmaStepDownToSafeClock(')
                 + span(unit, '    bool geniDmaXfer(', '    void runDmaSurveyOrProbe('))
    # Keep the I transport's fixed TCXO limit, ordered MMIO and per-operation
    # cache line query. Its GPIO and DMA loaders retain their own chunk sizes.
    transport = replace(transport, ', geniDfsInfo[128]{}', '')
    transport = replace(transport, span(transport, '            size_t pos = 0;', '            for (unsigned l'), '')
    transport = replace(transport, span(transport, '                if (pos + 16 < sizeof(geniDfsInfo))',
                                        '            }\n            levelCount = kRcgDfsLevels;'), '')
    transport = replace(transport, 'chooseFastDmaSpiClock(dmaRequestedHz,', 'chooseDmaSpiClock(kDmaTargetSpiHz,')
    require(transport.count('const uintptr_t line = cacheLineBytes;') == 3, 'DMA cache geometry')
    transport = transport.replace('const uintptr_t line = cacheLineBytes;', 'const uintptr_t line = dcacheLineBytes();')
    transport = replace(transport, span(transport, '        const unsigned txBytes =', '        DmaDiag diag{};'), '')
    transport = replace(transport, 'mmioWrRelaxed(geniSe, off, v);', 'mmioWr(geniSe, off, v);')
    transport = replace(transport, '[&]() { return fastNowUs(); }', '[]() { return nowUs(); }')
    transport = replace(transport, '[&](uint32_t us) { delayUsFast(us, allowSleep); }',
                        '[](uint32_t us) { IODelay(us); }')
    transport = replace(transport, '&diag,\n            xferTimeoutUs, geniClockHz, true);', '&diag);')
    # On a non-SPI engine the probe must fail before the quiesce path
    # is allowed to write SE registers. Preserve the original clock votes.
    transport = replace(transport, '        dmaSeClocked = true;\n', '')
    transport = replace(transport, '        geniFifoDepth = depth;', '        dmaSeClocked = true;')
    transport = replace(transport, 'geniFifoDepth = 0, geniClockHz = 0, geniFailCount = 0', 'geniClockHz = 0')
    probe = span(transport, '    bool geniDmaConfigureClockAndProbe(', '    bool geniDmaQuiesceSe(')
    transport = replace(transport, probe, re.sub(r'\bclk\b(?![=])', 'choice', probe))
    transport = re.sub(r'\bwidth\b', 'fifoWidth', transport)
    transport = replace(transport, ' pt=%#llx', '')
    transport = replace(transport, '(unsigned long long)dmaAllocPa, kTxIovaBase', 'kTxIovaBase')
    transport = replace(transport, 'return erhaitouch::genispi::dmaConfigureSe(',
                        'DmaDiag diag{};\n        const bool seReady = erhaitouch::genispi::dmaConfigureSe(')
    transport = replace(transport, '            choice, depth);', '''            choice, depth, &diag);
        if (diag.reset == DmaDiag::Reset::failed) finishDmaStop(false);
        return seReady;''')
    transport = replace(transport, '        mmioWr(geniSe, erhaitouch::genispi::kSeIrqEn, 0u);\n', '')
    transport = replace(transport, '        ++dmaFailCount;', '''        if (diag.reset != DmaDiag::Reset::none)
            finishDmaStop(diag.reset == DmaDiag::Reset::confirmed);
        ++dmaFailCount;''')
    transport = replace(transport, 'if (!geniDmaActive) return false;',
                        'if (!geniDmaActive || dmaStopFailed) return false;')
    transport = replace(transport, 'if (!geniSe || !dmaTxVirt',
                        'if (dmaStopFailed || !dmaSeClocked || !geniSe || !dmaTxVirt')
    (d/'DmaTransport.inc').write_text(transport)
    # Keep the original file path, padded size and digest from patch_y700_touch.py.
    board = d/'ErhaiBoard.h'
    body = board.read_text()
    body = replace(body, 'width = 2400, height = 3392', 'width = 1904, height = 3040')
    body = replace(body, 'spiMaxHz = 12000000', 'spiMaxHz = 10000000')
    body = replace(body, span(body, 'constexpr uint8_t digest[]', '};'),
                   'constexpr uint8_t digest[] = {\n    ' + ','.join(f'0x{v:02x}' for v in FIRMWARE) + '\n')
    board.write_text(body)
    sp.run([sys.executable, '-B', TOUCH/'board-header.py', ROOT/'y700-macos/boards/erhai/board.toml',
            d/'TouchBoard.h'], check=True)
    sp.run(['git', 'apply', '--whitespace=error', HERE/'core.patch'], cwd=d, check=True)
    for file, expr, kind in (
        ('Nt36536.cpp', '(rx << 1) | (bus[0].regs[1] & 1)', 'uint8_t'),
        ('Nt36536.cpp', 'value >> (8*i)', 'uint8_t'),
        ('StylusHid.h', 'p[0]|uint16_t(p[1])<<8', 'uint16_t'),
        ('StylusHid.h', 'uint16_t(0x7f)|(uint16_t(sub)<<8)', 'uint16_t'),
    ):
        path = d/file
        path.write_text(replace(path.read_text(), expr, f'{kind}({expr})'))
    return d


def route(text):
    # Remove all fixed offsets and private method labels from the candidate.
    text = replace(text, span(text, 'extern "C" void contacts(', 'extern "C" void *copyBuffer'),
                   '#include "Route.h"\n' +
                   ''.join(f'static constexpr auto {n} = y7source::Core::{n};\n' for n in BRIDGE))
    text = replace(text, span(text, 'static inline void *device(', 'struct Output {'), '')
    text = replace(text, '    auto *bytes=static_cast<uint8_t *>(self);\n', '')
    text = replace(text, '!bytes[0x20f]', '!penBusy(self)')
    text = replace(text, 'void y7_cancel(void *self,const void *original)',
                   'void y7_cancel(void *self,const void *original,bool lost)')
    text = replace(text, 'static Router router;', 'static Router router;\nstatic unsigned lastMoves, lostMoves, lossBlocked;')
    text = replace(text, 'void y7_contacts(void *self,const Finger *f,unsigned n) {',
                   'void y7_contacts(void *self,const Finger *f,unsigned n,unsigned downs,unsigned moves,unsigned unresolved) {')
    # Only an unambiguous MOVE -> loss -> DOWN can reopen an ID before
    # observing lift. A continuing DOWN (or MOVE) must not start a tap.
    text = replace(text, '    Y7Rect rect{};', """    const unsigned restart=lostMoves & downs;
    router.seen &= ~restart;
    router.blocked &= ~restart;
    lostMoves=lastMoves=0;
    Y7Rect rect{};""")
    text = replace(text, '    Batch b=router.route(f,n,rect,view);',
                   """    const unsigned retain=router.blocked & unresolved;
    Batch b=router.route(f,n,rect,view);
    router.blocked |= retain;
    router.seen |= retain;
    // An unambiguous MOVE can qualify a later separate loss, but
    // never revive IDs blocked by a viewport change or its margins.
    lossBlocked &= router.blocked;
    lastMoves=moves & router.seen & (~router.blocked | lossBlocked);""")
    text = replace(text, '    router={};', """    const unsigned held=router.seen;
    lossBlocked=lost ? held & (~router.blocked | lossBlocked) : 0;
    router={};
    if(lost){
        router.blocked=router.seen=held;
        lostMoves=lastMoves & held;
    } else lostMoves=lastMoves=0;""")
    require(all(s not in text for s in ('0x1e8', '0x20f', '__ZN13ErhaiTouchHID')), 'legacy layout')
    return text


def output(*args):
    return sp.check_output(args, text=True).strip()


def build(work, d, router):
    # IOHIDDevice.h in the public kernel SDK includes a private key list
    # unused by these classes. Keep the actual SDK class declarations.
    (work/'IOKit/hid').mkdir(parents=True)
    (work/'IOKit/hid/IOHIDPrivateKeys.h').write_text('#include <IOKit/hid/IOHIDKeys.h>\n')
    (work/'MacTypes.h').write_text('#include <libkern/OSTypes.h>\n')
    sdk = Path(output('xcrun', '--show-sdk-path'))/'System/Library/Frameworks/Kernel.framework/Headers'
    flags = ['/usr/bin/clang++', '-target', 'arm64e-apple-macosx26.0', '-std=c++17', '-mkernel',
             '-fapple-kext', '-fno-c++-static-destructors', '-O2', '-ffreestanding', '-ffixed-x18',
             '-mno-red-zone', '-fno-jump-tables', '-fno-exceptions', '-fno-rtti', '-mgeneral-regs-only',
             '-fno-builtin', '-fstack-protector-strong', '-Wall', '-Wextra', '-Werror', '-Wno-unused-parameter',
             '-Wno-sign-conversion', '-Wno-shorten-64-to-32', '-Wframe-larger-than=4096', '-fstack-usage',
             '-I', work, '-I', d, '-I', NATIVE, '-I', ROOT/'y700_builtin', '-I', ROOT/'y700_peripherals', '-I', HERE]
    kernel = [*touch_flags(), '-DKERNEL', '-DKERNEL_PRIVATE', '-DKERNEL_BUILD', '-D__APPLE_API_PRIVATE',
              '-D__APPLE_API_UNSTABLE', '-D__APPLE_API_OBSOLETE', '-isystem', sdk,
              '-include', ROOT/'y700_dp/KernelTarget.h', '-include', HERE/'Kernel.h']
    for folder in ('smmu', 'tlmm', 'irq', 'include'):
        kernel += ['-I', DRIVERS/'common'/folder]
    (d/'Y700Native.cpp').write_text(route(router.read_text()))
    for name, extra in (('Nt36536', kernel), ('Y700Native', ['-DY700_BUILTIN'])):
        obj = work/(name+'.o')
        sp.run([*flags, *extra, '-c', d/(name+'.cpp'), '-o', obj], check=True)
        require('arm64e' in output('file', obj), name)
        require(not re.search(r'\s(?:blr|br)\s+x\d+', output('llvm-objdump', '-d', obj)), name)
        usage = max(int(line.split('\t')[1]) for line in obj.with_suffix('.su').read_text().splitlines())
        require(usage < 4096 and b'___chkstk_darwin' not in obj.read_bytes(), 'stack usage')
        print('PASS touch', name, 'arm64e, maximum static stack', usage)
    audit(work)


def audit(work):
    core = work/'Nt36536.o'
    router = work/'Y700Native.o'
    imports = set(output('llvm-nm', '-u', '-j', core).split())
    exports = set(output('llvm-nm', '-g', '--defined-only', '-j', router).split())
    required = {'_y7_contacts', '_y7_cancel', '_y7_configure', '_y7_descriptor'}
    require(required <= imports & exports, 'routing call sites')
    calls = Counter(line.split()[-1] for line in output('otool', '-rv', core).splitlines()
                    if ' BR26 ' in line and line.split()[-1] in required)
    require(calls['_y7_cancel'] >= 1 and set(calls) == required, 'missing direct routing calls')
    require({'_SHA256_Init', '_SHA256_Update', '_SHA256_Final', '_sm8750_gcc_vote_owner',
             '_sm8750_apps_smmu_owner'} <= imports, 'firmware or shared locks')
    linked = (set(output('llvm-nm', '-u', '-j', router).split()) &
              set(output('llvm-nm', '-g', '--defined-only', '-j', core).split()))
    require(all(any('y7source' in s and n in s for s in linked) for n in BRIDGE), 'typed core calls')
    check_image(core.read_bytes())
    print('PASS touch bidirectional routing, firmware and panel descriptor')


def check_image(data):
    require(data.count(FIRMWARE) == 1 and b'/Library/Firmware/novatek/nt36536-xn242.bin' in data,
            'padded board firmware')
    require(b'elden-touch-dma' in data and b'geni-se4-dma' in data, 'DMA path')
    for flag, marker in VARIANTS.values():
        require((marker in data) == (flag in touch_flags()), 'wrong touch experiment')
    require(data.count(bytes.fromhex('469c0409308102466c0709318102')) == 8, 'portrait HID slots')


def check_pair(old, work):
    def abi(path):
        symbols = set(output('llvm-nm', '-g', '--defined-only', '-j', path).split())
        auth = Counter(row.split()[-1] for row in output('otool', '-rv', path).splitlines()
                       if ' AUTH ' in row)
        return symbols, auth

    for name in ('Nt36536.o', 'Y700Native.o'):
        before, old_auth = abi(old/name)
        after, new_auth = abi(work/name)
        extra = {sym for sym in after if 'y7source4Core' in sym}
        require(len(extra) == (5 if name == 'Nt36536.o' else 0), 'core bridge')
        require(before == after - extra and old_auth == new_auth, f'{name}: export or AUTH change')
        print('PASS', name, len(before), 'original exports,', sum(old_auth.values()), 'AUTH targets')


def install(w, k):
    w = w.resolve()
    require(k.resolve() == w/'native-kexts' and w != (ROOT.parent/'work').resolve(), 'staging only')
    manifest = k/'ErhaiTouch.json'
    module = k/'ErhaiTouch'
    objects = json.loads((module/'objects.json').read_text())
    names = ['Nt36536.o', 'Y700Native.o']
    for name in names + ['feedback.o', 'pulse.o']:
        require(objects.count('/build/native-kexts/ErhaiTouch/'+name) == 1 and
                (module/name).is_file() and (module/name).resolve() == module/name, name)
    spec = json.loads(manifest.read_text())
    deps = spec['libraries']
    lock = 'org.erhai.driver.ARMPlatformStandIn'
    require(lock not in deps, 'unexpected platform dependency')
    deps[lock] = json.loads((k/'ARMPlatformStandIn.json').read_text())['version']
    with tempfile.TemporaryDirectory(dir=w) as tmp:
        work = Path(tmp)
        build(work, stage(work), w/'Touch.cpp')
        check_pair(module, work)
        for name in names:
            (work/name).replace(module/name)
    manifest.write_text(json.dumps(spec))


def gesture_host(work):
    # Independent source-only qualification, no donor files or target inputs.
    exe = work/'test_double_tap_intent'
    sp.run([os.environ.get('CXX', 'c++'), '-std=c++17', '-O1', '-Wall', '-Wextra', '-Werror',
            '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
            HERE/'test_double_tap_intent.cpp', '-o', exe], check=True)
    sp.run([exe], check=True)


def host(work, d):
    (d/'Y700Native.cpp').write_text(route((NATIVE/'driver.cpp').read_text()))
    # Use the staged worker and its actual HID dispatch order in the frame replay.
    core = (d/'Nt36536.cpp').read_text()
    transport = (d/'DmaTransport.inc').read_text()
    (d/'ResetCommands.inc').write_text(transport[transport.index('        if (!programSe) return true;'):])
    reload = span(core, 'bool ErhaiTouchHID::reloadCascadeFirmware()', '// Both execution paths serialize')
    (d/'Reload.inc').write_text(replace(reload, 'ErhaiTouchHID::', ''))
    (d/'LoadImage.inc').write_text(span(core, 'IOBufferMemoryDescriptor *loadImage() {', '\n}\n}\n')+'\n}\n')
    (d/'Download.inc').write_text(span(core, 'bool ErhaiTouchHID::download(', 'bool ErhaiTouchHID::report()'))
    (d/'Write.inc').write_text(span(core, '    void selectPage(', '    void word('))
    (d/'ReadTouchFrame.inc').write_text(span((HERE/'DmaLifecycle.inc').read_text(),
                                             'bool readTouchFrame(', 'void fallbackToBitbang('))
    (d/'ReleasePen.inc').write_text(span(core, '    bool releasePen()', '    void sendPen()'))
    # Exercise the actual HID startup and teardown around the simulated controller.
    start = span(core, 'bool ErhaiTouchHID::start(', 'void ErhaiTouchHID::stop(')
    close = span(core, 'void ErhaiTouchHID::releaseBus()', 'bool ErhaiTouchHID::start(')
    (d/'ScreenStart.inc').write_text(
        span(start, '    screenReportBuf = ', '    bool ready=interrupt.open(') +
        span(start, '    if (!IOService::start(provider))', '    if (injectEnabled) {'))
    (d/'ScreenClose.inc').write_text(
        span(close, '    OSSafeReleaseNULL(firmware);', '    if (injectLock)') +
        span(close, '    if(pen){releasePen();', '    releaseDma();'))
    (d/'ScreenPublish.inc').write_text(
        span(core, 'bool ErhaiTouchHID::publishNative()', 'void ErhaiTouchHID::nativeStatus('))
    (d/'WaitWorker.inc').write_text(
        span(core, 'void ErhaiTouchHID::waitWorker(', '// The shared primary handler'))
    (d/'Worker.inc').write_text(
        span(core, 'void ErhaiTouchHID::cancelAllTouches()', 'void ErhaiTouchHID::playInject()') +
        span(core, 'bool ErhaiTouchHID::report()', 'void ErhaiTouchHID::displayPowerChanged(') +
        span(core, 'uint32_t ErhaiTouchHID::serviceStep()', 'void ErhaiTouchHID::waitWorker('))
    fixture = (NATIVE/'TestTouchMap.h').read_text()
    require(fixture.count('instance[0x20f]') == 2, 'pen fixture')
    (d/'TestTouchMap.h').write_text(fixture.replace('instance[0x20f]', 'core.penReport[1]'))
    for src in (d/'tests/geni_spi_host.cpp', d/'tests/touch_dma_host.cpp', d/'tests/wake.cpp',
                HERE/'test_lifecycle.cpp', HERE/'test_transport.cpp', HERE/'test_route.cpp',
                HERE/'test_start.cpp', HERE/'test_frames.cpp', HERE/'test_firmware_file.cpp',
                HERE/'test_firmware.cpp', HERE/'test_report.c'):
        exe = work/src.stem
        compiler = ['cc', '-std=c17'] if src.suffix == '.c' else ['c++', '-std=c++17']
        sp.run([*compiler, '-O1', '-Wall', '-Wextra', '-Werror',
                *(touch_flags() if src.name == 'test_firmware.cpp' else []),
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
                '-DY700_BUILTIN', '-I', d, '-I', HERE, '-I', DRIVERS/'common/include', '-I', ROOT/'y700_builtin', '-I', NATIVE,
                src, '-o', exe], check=True)
        sp.run([exe], check=True)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--gesture-host-only', action='store_true', help='offline FC touch intent checks only')
    parser.add_argument('--kernel', action='store_true', help='also compile the arm64e pair on macOS')
    experiments = parser.add_mutually_exclusive_group()
    experiments.add_argument('--touch-dma-burst', dest='variant', action='store_const', const='burst')
    experiments.add_argument('--touch-gpio-control', dest='variant', action='store_const', const='gpio')
    args = parser.parse_args()
    if args.variant:
        os.environ['Y700_TOUCH_VARIANT'] = args.variant
    with tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        if args.gesture_host_only:
            if args.kernel or args.variant:
                parser.error('gesture-only checks cannot build a kernel or stage a transport variant')
            gesture_host(work)
            sys.exit(0)
        gesture_host(work)
        src = stage(work)
        host(work, src)
        if args.kernel:
            build(work, src, NATIVE/'driver.cpp')
