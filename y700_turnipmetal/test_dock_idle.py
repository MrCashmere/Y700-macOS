# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Execute the staged power owner, USB view and loan decisions against a host PM queue."""
from pathlib import Path
import os
import subprocess as sp
import sys
import tempfile
from unittest.mock import patch
from display import HERE, ROOT, once
import dock_sleep

DUAL = ROOT/'y700_dual'
sys.path[:0] = [str(DUAL), str(ROOT/'y700_peripherals')]
from y700_charge import build
import additions
import board
import host_build
import overlay
import power_telemetry
import test_ppm


def supply(w):
    with patch.object(board, 'kernel', side_effect=StopIteration):
        try:
            board.supply(w, w, None, [])
        except StopIteration:
            return (w/'ErhaiPower.cpp').read_text()
        raise AssertionError('missing staged unit')


def readback():
    from y700_ci import evidence
    key = ('ErhaiPower', b'__TEXT')
    other = ('Other', b'__TEXT')
    idle, route = b'Y700 USB host or DisplayPort dock\0', b'Y700DataRoute\0'
    marker = idle + route
    pins = evidence.baseline()['boot_sha256']
    with patch.dict(os.environ, {}, clear=True):
        dock_sleep.verify_reason({key: (0, b'')}, ('panel', pins['panel']))
        dock_sleep.verify_reason({key: (0, marker)}, None)
        for raw, misplaced in ((b'',marker), (marker*2,b''), (marker[:-1],b''), (marker,marker), (b'',b''),
                               (idle,b''), (route,b''), (route,idle), (idle,route), (marker+route,b'')):
            for archive in (None, ('panel', pins['full'])):
                try:
                    dock_sleep.verify_reason({key: (0, raw), other: (0, misplaced)}, archive)
                except ValueError:
                    continue
                raise AssertionError('accepted unpaired dock marker')
    print('PASS exact historical profile, fresh owner and twenty wrong dock markers')


def test(w):
    readback()
    p = w/'ErhaiPower.cpp'
    power = supply(w)
    host = host_build.stage(w).read_text()
    for source in (power, host, dock_sleep.power_source(power), dock_sleep.host_source(host)):
        assert 'y700_dock_' not in source and 'DockIdle.inc' not in source
    p.write_text(dock_sleep.power_source(power, idle=True))
    host = dock_sleep.host_source(host, idle=True)
    power_telemetry.direct(w)
    plain = p.read_text()
    build.prepare(w)
    for s in (plain, p.read_text()):
        assert s.count('#include "UsbPublish.inc"') == s.count('syncUsbRoute();') == 1
        assert 'publishPresence();\n        syncUsbRoute();\n        IOLockLock(runtime.lock);' in s
        assert s.count('syncDockIdle();') == s.count('dockRegister();') == s.count('dockStop();') == 1
        assert s.index('if (!registered)') < s.index('    for (;;) {\n        syncDockIdle();') < s.index('        Frame packet;')
        assert s.index('if (!ch) return false;') < s.index('service->registerService();') < s.index('dockRegister();')
        assert s.index('void stop(IOService *provider)') < s.index('dockStop();') < s.index('IOService::stop(provider)')
        assert 'cancelSystemSleep' not in s and s.count('#include "DockIdle.inc"') == 1
    assert 'erhaipower::chargeStop();' in p.read_text() and 'erhaipower::chargeStop();' not in plain
    (w/'signal.inc').write_text(plain[plain.index('static void signal()'):plain.index('#include "DockIdle.inc"')])
    src = (DUAL/'test_loan.cpp').read_text()
    src = src[:src.index('void refused()')]+'}\n'
    src = once(src, '    void *self=nullptr;', '''
    Manager *self=this;
    bool guard=false, hostRole=false;
    unsigned summaries=0;
    void setProperty(const char *key,bool value) {
        assert(!strcmp(key,"Y700HostSleepGuard"));
        guard=value;
    }
    void setProperty(const char *key,const char *value) {
        if (!strcmp(key,"sm8750-usbhost-summary")) ++summaries;
        if (!strcmp(key,"sm8750-usbhost-role")) hostRole=!strcmp(value,"host");
    }
''' + host[host.index('const char *orientationWord'):host.index('// Levels 3 and 4:')].replace('IOService *self','Manager *self'))
    src = once(src, '        const bool published=true;', '')
    src = once(src, '        const auto v=portView(w);', '''        follow(ready);
    }
    void follow(bool ready) {
        const bool published=true;
        const auto v=portView(w);
        char line[512];
        publishPort(self,true,w,v,rs,line,sizeof line);
        assert(hostRole == (v.role.role==Role::host));
        assert(bool(y700_dock_users() & DockRole)==hostRole);''')
    src = once(src, '        if (ask==kAskRelease)', '''        assert(guard && (y700_dock_users() & DockLoan));
        if (ask==kAskRelease)''')
    (w/'manager.inc').write_text(src)
    (w/'r2.inc').write_text('assert(false);\n')
    start = host.index('    const bool detached = session.follow(')
    (w/'r3.inc').write_text(host[start:host.index('    if (gLive.active && nowMs() >= gLive.nextPoll)',start)])
    # Include the original pass clock and execute both publication and logging.
    (w/'history.inc').write_text(host[host.index('  Sm8750UsbcObservation previous'):host.index('  if (gArgs.uor)')])
    clock = host.index('\n', host.index('    const uint32_t seen = gPortWake.now();'))
    relay = host.index('    // Messages from the relay.',clock)
    read = host.index('    if (ucsiOn) {',relay)
    (w/'port-view.inc').write_text(host[clock:relay]+host[read:host.index('    // The switch and the loan',read)])
    with patch.object(overlay, 'WORK', w), patch.object(overlay, 'POWER', w):
        overlay.prepare()
    dual = additions.dual_source(w/'Dual.c')
    dual.write_text(dock_sleep.dual_source(dual.read_text(), idle=True) +
                    '\nvoid reset_mux(void) { model_pin[0]=1; model_pin[1]=0; }\n')
    (w/'ppm.inc').write_text(test_ppm.dual)
    (w/'DpExt.h').write_bytes((HERE/'DpExtTm03.h').read_bytes())
    args = ['-O1', '-Wall', '-Wextra', '-Werror', '-fno-sanitize-recover=all']
    for inc in (w, HERE, DUAL, host_build.host, host_build.usb, board.soc/'dp', board.drivers/'common/include',
                board.power, board.power/'protocol',
                board.drivers/'common/smmu', *[f.parent for f in board.power.glob('*/PortEvents.h')]):
        args += ['-I', inc]
    for sanitizer in ('address,undefined', 'thread'):
        flags = [*args, '-fsanitize='+sanitizer]
        for unit in (dual, DUAL/'Y700Events.c'):
            sp.run(['/usr/bin/clang', '-std=gnu11', '-DMODEL', *flags, '-c', unit,
                    '-o', w/(unit.stem+'.o')], check=True)
        sp.run(['/usr/bin/clang++', '-std=c++20', '-DPORT_MODEL', '-DY700_DOCK_SLEEP', *flags,
                HERE/'test_dock_idle.cpp', ROOT/'y700_peripherals/ports.cpp', w/'Dual.o',
                w/'Y700Events.o', '-o', w/'idle'], check=True)
        sp.run([w/'idle'], check=True, timeout=30)
        for timing in ('stop-before-channel','stop-before-register','pd-ports','port-log'):
            sp.run([w/'idle', timing], check=True, timeout=30)


if __name__ == '__main__':
    with tempfile.TemporaryDirectory() as t:
        test(Path(t).resolve())
