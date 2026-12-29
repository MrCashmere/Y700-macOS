# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Protect a live controller loan across a stale port report, after the I comparison."""
import json
import os
from pathlib import Path
import shutil
import subprocess as sp
from display import HERE, ROOT, once

DP = ROOT/'y700_dp'
POWER = ROOT/'y700_power'
POLICY = ROOT/'y700-macos/drivers/common/policy/Sm8750Policy'


def dual_source(s, *, idle=False):
    # A transport probe is not a detach. Each actual channel reset and
    # UCSI relink invalidates both ports once, before draining the inbox.
    s = once(s, '{ ports = (typeof(ports)){0}; y700_port_status(1,0); y700_port_status(2,0); }',
             'ports = (typeof(ports)){0};')
    # sm8750_contract_link preserves seq but clears the last published STATUS.
    # Probe behind a PD sink once per link, even if reset lost both change bits.
    s = once(s, '(!c->seq || lost_data)', '(!c->status_bytes || lost_data)')
    if idle:
        s = once(s, '} ports;', '''    uint64_t decided_ms;
    unsigned reason, seq, generation, failures, connector, flags;
} ports;
#include "UsbDecision.inc"''')
        failure = '        sm8750_contract_fail(c, SM8750_CONTRACT_CHANGED, 0);'
        s = once(s, failure, failure+'\n        remember_usb(c, Y7UsbMuxFailed, now);')
        commit = '    sm8750_contract_publish(c, now);\n'
        s = once(s, commit+'        sm8750_contract_refresh(c);',
                 commit+'        remember_usb(c, Y7UsbNone, c->updated_ms);\n        sm8750_contract_refresh(c);')
        s = once(s, commit+'    return 2;', commit+'''    const unsigned reason = pure_pd_charger ? Y7UsbPower : !data ? Y7UsbNone :
        other_pc && usb_host ? Y7UsbPreferred : partner == 1 ? Y7UsbPc : Y7UsbPeripheral;
    remember_usb(c, reason, c->updated_ms);
    return 2;''')
    # Only a validated STATUS can grant the route. A conflicting VERIFY
    # can still revoke it before the codec reports CONTRACT_CHANGED.
    return once(s, 'if(c->stage==Sm8750ContractStatus)y700_port_status(c->connector,flags);',
                '''if (c->stage == Sm8750ContractStatus)
        y700_port_status(c->connector,flags);
    else if (c->stage == Sm8750ContractVerify && c->connector == 1 &&
             (!(flags & (1u << 19)) || (flags >> 29) == 6))
        y700_port_status(1,0);''')


def sleep_clock(s):
    # Origin: https://github.com/yzddmr6/onepluspad-2pro-macos d46583378349a2010e50444a0def4e48c51325b9
    # k27 0062 rewinds absolute time. Keep every PBM and UCSI deadline on that clock.
    s = once(s, '#include <kern/clock.h>', '#include <kern/clock.h>\n#include <mach/mach_time.h>')
    s = once(s, '''static uint64_t asleep;            // s2idle time; the charge model runs on awake time
 // held while the AP supervises a charge
''', '')
    s = once(s, 'static void signal() {', '''static bool wokeFromSleep(uint64_t &seen) {
    // Compare the lower bound of this offset with the previous upper bound.
    // Preemption between reads cannot invent a sleep or count it twice.
    const uint64_t before = mach_continuous_time();
    const uint64_t awake = mach_absolute_time();
    uint64_t ns;
    const bool primed = seen != UINT64_MAX;
    if (primed) {
        if (before < awake) return false;
        absolutetime_to_nanoseconds(before - awake, &ns);
        const uint64_t total = ns / 1000000;
        if (total < seen || total - seen < 100) return false; // ErhaiPower d4658337
    }
    const uint64_t after = mach_continuous_time();
    if (after < awake || after < before) return false;
    absolutetime_to_nanoseconds(after - awake, &ns);
    seen = ns / 1000000;
    return primed;
}
static void signal() {''')
    s = once(s, '    for (;;) {\n        Frame packet;', '''    uint64_t seenSleep = UINT64_MAX;
    for (;;) {
        Frame packet;''')
    s = once(s, '            uint64_t sleepStart = uptimeMs();\n', '')
    # Sample even when an inbox or a callback bypasses the timed wait. A new
    # PMIC session already resets the input, wire state and both ports.
    start = s.index('            uint64_t wokeAt = uptimeMs();')
    end = s.index('        }\n        runtime.wake = false;', start)
    wake = s[s.index('                session.model.wake();', start):end]
    for stamp in ('sent_ms', 'command_ms', 'poll_ms', 'notify_ms', 'reset_ms'):
        wake = once(wake, f'                if (c.{stamp}) c.{stamp} += slept;\n', '')
    s = once(s, s[start:end], '')
    reset = '        if (session.epoch != epoch || session.pd != pd || session.ready != ready) {'
    s = once(s, reset, '        const bool woke = wokeFromSleep(seenSleep);\n'+reset)
    reset_done = '            reset(epoch, pd, ready); flag("PMICChannelUp", up);\n'
    return once(s, reset_done, reset_done+'''        } else if (woke && ready) {
            IOLockLock(runtime.lock);
            if (runtime.up && runtime.epoch == epoch) {
                const uint64_t wokeAt = uptimeMs();
'''+wake+'''            IOLockUnlock(runtime.lock);
''')


def power_source(s, *, idle=False):
    s = sleep_clock(s)
    # Only the GLINK worker owns both the session and the published samples.
    # Carry a wake to the first accepted sample, even through a rejected batch.
    s = once(s, 'struct Session {', 'struct Session {\n    bool reserveAfterWake;')
    s = once(s, '                session.model.wake();',
             '                session.model.wake();\n                session.reserveAfterWake = true;')
    publish = '    bool valid = publish(runtime.service, b, session.contract, view, now);'
    s = once(s, publish, '    view.afterWake = session.reserveAfterWake;\n' + publish +
             '\n    if (valid) session.reserveAfterWake = false;')
    if idle:
        s = '#include "DockInputs.h"\n#include "DockRoute.h"\n#include "UsbRoute.h"\n'+s
        s = once(s, 'static void wakeWorker()', '#include "DockIdle.inc"\nstatic void wakeWorker()')
        s = once(s, 'static Session session;', 'static Session session;\n#include "UsbPublish.inc"')
        s = once(s, '        publishPresence();', '        publishPresence();\n        syncUsbRoute();')
        s = once(s, '        Frame packet;', '        syncDockIdle();\n        Frame packet;')
        s = once(s, '    service->registerService();', '    service->registerService();\n    dockRegister();')
        stop = '    void stop(IOService *provider) override {'
        s = once(s, stop, stop+'\n        erhaipower::dockStop();')
    s = once(s, '#include "Y700Pan.h"', '#include "PanReconnect.h"')
    s = once(s, 'constexpr unsigned slots = 32;', 'constexpr unsigned slots = y700pan::capacity;')
    # These messages would be discarded by dispatch anyway. Keep them
    # from occupying the new session's notification/reply reservations.
    s = once(s, '    if (runtime.up != bool(up)) { runtime.up = up; ++runtime.epoch; }',
             '''    if (runtime.up != bool(up)) {
        runtime.up = up;
        ++runtime.epoch;
        runtime.count = runtime.head = 0;
    }''')
    s = once(s, '    if (runtime.up && runtime.count < slots) {',
             '''    if (runtime.count && runtime.inbox[runtime.head].pd != generation)
        runtime.count = runtime.head = 0;
    if (runtime.up && y700pan::room(runtime, bytes, size)) {''')
    s = once(s, '    UsbcPanState port;', '''    UsbcPanState port;
    y700pan::Reconnect pan;
    y700pan::Wire wire;''')
    s = once(s, 'usbc_pan_receive(&session.port, f.bytes, f.size)',
             'session.wire.receive(session.port, f.bytes, f.size, now)')
    s = once(s, '        int change = y700_receive(&c, now, f.bytes, f.size);',
             '''        const bool checkingStatus = session.wire.checking(c, now);
        int change = y700_receive(&c, now, f.bytes, f.size);
        session.wire.checked(checkingStatus, change, c, now);
        session.pan.status(now);''')
    # Channel state can change after the worker sampled ready, even
    # during drain. Never hold runtime.lock across an ADSP call.
    s = once(s, '''        const UsbcPanState saved = s.port;
        unsigned n = usbc_pan_next(&s.port, bytes);
        if (n && sm8750_adsp_send(runtime.channel, bytes, n)) {
            s.port = saved;
        }''', '''        uint32_t generation;
        const bool live = sm8750_qrtr_charger_pd(&generation) == pdUp && generation == s.pd;
        IOLockLock(runtime.lock);
        const bool current = live && runtime.up && runtime.epoch == s.epoch && s.ready;
        IOLockUnlock(runtime.lock);
        if (!current) return;
        const auto action = y700pan::pump(s, runtime.channel, bytes, now);
        if (action == y700pan::Action::subscribe)
            IOLog("Y700 PAN: awaiting port 0, requesting notifications again\\n");
        if (action == y700pan::Action::recovering)
            IOLog("Y700 PAN: recovery after fresh UCSI status, two replies outstanding\\n");''')
    # Wake can rebuild UCSI under runtime.lock. Defer port invalidation
    # until the worker is outside that lock, before it receives new state.
    # Move the timed UCSI-only restart before the drain. Otherwise a new
    # PAN received in the deadline batch is published and erased next pass.
    # The probe is still issued by pump, after old replies have drained.
    s = once(s, '''        if (now >= relinkAt) {
            sm8750_contract_link(&c, true);
            c.connector = ERHAI_UCSI_CONNECTOR;
            ++relinks; relinkAt = 0;
        }
''', '')
    s = once(s, '                if (ready && c.quarantined) {',
             '''                session.wire.invalidate(wokeAt);
                if (ready && c.quarantined) {''')
    s = once(s, '                    sm8750_contract_link(&c, true);',
             '''                    sm8750_contract_link(&c, true);
                    relinkAt = 0;
                    session.pan.relink = true;''')
    marker = '        // Drain every queued reply before running deadline/refresh logic'
    return once(s, marker, '''        if (ready && session.contract.quarantined && relinkAt && uptimeMs() >= relinkAt) {
            sm8750_contract_link(&session.contract, true);
            session.contract.connector = ERHAI_UCSI_CONNECTOR;
            ++relinks;
            relinkAt = 0;
            session.pan.relink = true;
        }
        if (session.pan.relink) {
            session.pan = {};
            session.wire.invalidate(uptimeMs());
            y700_port_status(1,0);
            y700_port_status(2,0);
        }
''' + marker)


def host_log(s):
    # Origin: https://github.com/yzddmr6/onepluspad-2pro-macos f9c02ec8e46b01d1980df33f423c7383f698836c
    # Keep the raw UCSI diagnostic and every publication. Defer just the
    # role and summary lines during a reread of the same unexpired sample.
    s = once(s, '  Sm8750UsbcObservation previous = {};', '''  Sm8750UsbcObservation previous = {};
  PortView logged;
  bool waiting = false;''')
    s = once(s, '    bool viewDirty = first;', '    const bool wasWaiting = waiting;\n    bool viewDirty = first;')
    read = '      const bool fresh = observePort(w, observed, now);'
    s = once(s, read, read+'''
      waiting = !viewDirty && (ready || wasWaiting) && observed.owned && observed.ready &&
          !observed.valid && !observed.status_bytes && observed.connector == previous.connector &&
          observed.generation == previous.generation && observed.seq == previous.seq &&
          observed.version == previous.version && observed.ucsi_version == previous.ucsi_version &&
          observed.updated_ms == previous.updated_ms && observed.expires_ms == previous.expires_ms &&
          now >= observed.updated_ms && now <= observed.expires_ms;''')
    s = once(s, '      if (nv.role.role != v.role.role || nv.connected != v.connected || nv.known != v.known)',
             '      if (!waiting && (nv.role.role != logged.role.role || nv.connected != logged.connected || nv.known != logged.known))')
    # A prolonged loss can end the quiet interval without a new publication.
    return once(s, '      if (strcmp(line, lastLine)) {', '''    }
    if (!waiting && (viewDirty || wasWaiting)) {
      logged = v;
      if (strcmp(line, lastLine)) {''')


def host_source(s, *, idle=False):
    # publishPort() describes today's witnesses. PortSession can still own
    # xHCI while they are stale. Cover the actual loan from before release
    # to confirmed device reclaim, including failed starts and held returns.
    s = once(s, '#include "HostLoan.h"', '#include "HostLoan.h"\n#include <libkern/c++/OSBoolean.h>')
    begin = '        note("usb-a2b loan BEGIN'
    loan = '        self->setProperty("Y700HostSleepGuard", kOSBooleanTrue);\n'
    returned = 'self->setProperty("Y700HostSleepGuard", kOSBooleanFalse);'
    if idle:
        s = host_log(s)
        s = '#include "DockInputs.h"\n'+s
        role = '  self->setProperty("sm8750-usbhost-role", roleName(v.role.role));'
        s = once(s, role, '  y700_dock_activity(DockRole,v.role.role==Role::host);\n'+role)
        loan = '        y700_dock_activity(DockLoan,true);\n'+loan
        returned = '{ '+returned+' y700_dock_activity(DockLoan,false); }'
    s = once(s, begin, loan+begin)
    for indent, step in ((10, 'gLoan.returned(gReturnSafe, gReturnSafe, reclaimed);'),
                         (6, 'y700Returned(gLoan, rs, ended, stopped, reclaimed);')):
        s = once(s, step, step+'\n'+' '*indent+'if (gLoan.phase == LoanPhase::device) '+returned)
    return s


def host_guard(w, k, idle):
    from additions import check_calls
    from board import kernel, here, usb, soc, power, drivers
    from host_build import host
    dest = k/'Sm8750UsbHost/Sm8750UsbHost.o'
    assert dest.is_file() and dest.resolve() == dest
    assert json.loads((dest.parent/'objects.json').read_bytes()).count(
        '/build/native-kexts/Sm8750UsbHost/Sm8750UsbHost.o') == 1
    source = w/'DockHost.cpp'
    source.write_text(host_source((w/'Y700Host.cpp').read_text(), idle=idle))
    obj = w/'DockHost.o'
    shutil.copyfile(dest, obj)
    kernel(source, obj, [w, here, usb, host, ROOT/'y700_usb3', soc/'dp', power/'Sm8750Power', power,
                         *(drivers/'common'/p for p in ('log','smmu','rpmh','spmi','irq'))])
    check_calls(obj)
    data = obj.read_bytes()
    for key in (b'Y700HostSleepGuard', b'sm8750-usb-handoff', b'sm8750-usb-domain', b'yuh', b'yhh'):
        assert data.count(b'\0'+key+b'\0') == 1, key
    obj.replace(dest)


def verify_idle(k):
    """Check both installed clients and the final charge or telemetry build."""
    from energy import out
    power = k/'ErhaiPower'
    activity = '_y700_dock_activity'
    for module in ('Sm8750UsbHost', 'Sm8750Dp'):
        assert activity in out('llvm-nm', '-uj', k/module/(module+'.o')).split(), module
    service = set(out('llvm-nm', '-uj', power/'ErhaiPower.o').split())
    readers = {'_y700_dock_listen', '_y700_dock_users'}
    assert readers <= service
    assert '_y700_data_route' in service
    assert '_y700_data_route' in out('llvm-nm', '-gUj', power/'Y700Dual.o').split()
    assert readers | {activity} <= set(out('llvm-nm', '-gUj', power/'ports.o').split())
    for call in ('createPMAssertion', 'releasePMAssertion'):
        assert any(call in name for name in service), call
    print('PASS TM03 dock idle publishers and power worker')


def verify_reason(segments, archive):
    import thermal
    expected = 0 if thermal.historical(archive) else 1
    for marker in (b'Y700 USB host or DisplayPort dock\0', b'Y700DataRoute\0'):
        if (segments['ErhaiPower', b'__TEXT'][1].count(marker) != expected or
                sum(data.count(marker) for (_, seg), (_, data) in segments.items() if seg == b'__TEXT') != expected):
            raise ValueError('wrong TM03 dock marker or owner')


def install(w, k):
    from additions import check_calls, sdk
    from energy import abi, out
    from board import kernel
    w, k = Path(w).resolve(), Path(k).resolve()
    assert k == w/'native-kexts' and w != (ROOT.parent/'work').resolve()
    # ErhaiPower is the single writer of both UCSI status and PAN snapshots.
    # Rebuild only the experimental copy with detach invalidation enabled.
    owner = k/'ErhaiPower/ports.o'
    assert owner.resolve() == owner and owner.stat().st_nlink == 1
    assert json.loads((owner.parent/'objects.json').read_bytes()).count(
        '/build/native-kexts/ErhaiPower/ports.o') == 1
    wrapper = w/'DockPorts.cpp'
    idle = bool(os.environ.get('Y700_TM03'))
    if idle:
        import dock_domain
        dock_domain.install(w, k)
        for header in ('DockInputs.h', 'DockInputs.inc', 'DockIdle.inc', 'DockRoute.h',
                       'UsbDecision.inc', 'UsbPublish.inc', 'UsbRoute.h'):
            with (w/header).open('xb') as stream:
                stream.write((HERE/header).read_bytes())
    wrapper.write_text('#define Y700_DOCK_SLEEP 1\n#include "' + str(ROOT/'y700_peripherals/ports.cpp') + '"\n' +
                       ('#include "DockInputs.inc"\n' if idle else ''))
    replacement = w/'DockPorts.o'
    sdk(wrapper, replacement)
    exports, auth = abi(owner)
    hints = {'_y700_dp_attached', '_y700_dp_alt_mode'}
    if idle:
        hints.update(('_y700_dock_activity', '_y700_dock_users', '_y700_dock_listen'))
    assert not exports & hints
    assert abi(replacement) == (exports | hints, auth)
    assert '_y700_pan_reset' in out('llvm-nm', '-u', replacement)
    replacement.replace(owner)
    # The staged power source is compiled below by power_telemetry.install.
    source = w/'ErhaiPower.cpp'
    assert source.resolve() == source and source.stat().st_nlink == 1
    source.write_text(power_source(source.read_text(), idle=idle))
    dual = k/'ErhaiPower/Y700Dual.o'
    assert dual.resolve() == dual and dual.stat().st_nlink == 1
    new = w/'DockDual.c'
    new.write_text(dual_source((w/'Dual.c').read_text(), idle=idle))
    sp.run(['/usr/bin/clang', '-target', 'arm64e-apple-macosx26.0', '-mkernel', '-O2', '-ffreestanding',
            '-ffixed-x18', '-mno-red-zone', '-fno-jump-tables', '-mgeneral-regs-only', '-fno-builtin',
            '-Wall', '-Wextra', '-Werror', '-Wno-sign-conversion', '-Wno-shorten-64-to-32',
            '-I', w, '-c', new, '-o', replacement], check=True)
    exports, auth = abi(dual)
    assert '_y700_data_route' not in exports
    assert abi(replacement) == (exports | ({'_y700_data_route'} if idle else set()), auth)
    assert '_y700_port_status' in out('llvm-nm', '-u', replacement)
    replacement.replace(dual)
    print('PASS long-edge UCSI admission, Verify revocation and PAN notification owner')
    dest = k/'Sm8750Policy/Y700Policy.o'
    assert dest.is_file() and dest.resolve() == dest
    assert json.loads((dest.parent/'objects.json').read_bytes()).count(
        '/build/native-kexts/Sm8750Policy/Y700Policy.o') == 1
    source = w/'DockPolicy.cpp'
    source.write_text('#include "DockPolicy.inc"\n' + once(
        (POWER/'policy.cpp').read_text(), '    perform(self, a, in, false);', '''    if (y700dp::displayOnly(a, result, docked)) {
        IOLog("Y700 DP: docked power key, display sleep only\\n");
        return y700power::idleDisplay;
    }
    perform(self, a, in, false);'''))
    obj = w/'DockPolicy.o'
    shutil.copyfile(dest, obj)
    kernel(source, obj, [DP, POWER, POLICY])
    check_calls(obj)
    assert b'Y700DPSleepGuard' in obj.read_bytes()
    assert b'Y700HostSleepGuard' in obj.read_bytes()
    host_guard(w, k, idle)
    obj.replace(dest)
    print('PASS arm64e docked short-press policy, original wake and undocked actions')
