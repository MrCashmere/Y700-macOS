# SPDX-License-Identifier: BSD-2-Clause-Patent
"""TB322FC power integration. Install only into the disposable --powerkit tree."""
from pathlib import Path
import json
import shutil
import subprocess as sp
from . import codec

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
DUAL = ROOT/'y700_dual'
POWER = ROOT/'y700-macos/drivers/soc/power'
once = codec.once


def source(s):
    for marker in ('#include "PanReconnect.h"', 'y700pan::room(', 'y700_receive(&c,', 'y700_data_view(',
                   'sm8750_contract_allow_firmware_pdos(&session.contract, 0);', 'Y700FirmwareManagedPower'):
        assert marker in s, marker
    s = once(s, '#include "ChargeControls.h"', '''#include "ChargeControls.h"
#include "BoardCharge.h"
#include <IOKit/IOMessage.h>''')
    s = once(s, 'static bool pdStop;', '''static bool pdStop;
static constinit BoardCharge y700charge{};
static IONotifier *chargeNotifier;
static void chargeInputEvent();
static void publishCharge(uint64_t now);''')
    s = once(s, '            sm8750_port_publish(f.bytes, f.size);', '''            if (f.bytes[12] < 3) chargeInputEvent();
            sm8750_port_publish(f.bytes, f.size);''')
    s = once(s, '        int change = y700_receive(&c, now, f.bytes, f.size);',
             '''        const bool oldSink = c.sink, oldConnected = c.connected, oldEvent = c.connector_event;
        int change = y700_receive(&c, now, f.bytes, f.size);
        if ((!oldEvent && c.connector_event) || oldConnected != c.connected ||
            (c.connected && oldSink != c.sink)) chargeInputEvent();''')
    s = once(s, '        if (result == PbmEnabled) session.awaitingSubscription = false;',
             '''        if (result == PbmEnabled) session.awaitingSubscription = false;
        if (result == PbmNotified && (b.last_notification == PBM_OP_USB_GET ||
            b.last_notification == PBM_OP_WLS_GET || b.last_notification == PBM_NOTIFY_OTG_ENABLE ||
            b.last_notification == PBM_NOTIFY_OTG_DISABLE)) chargeInputEvent();''')
    s = once(s, '    erhai_battery_init(&session.battery);', '''    erhai_battery_init(&session.battery);
    IOLockLock(runtime.lock);
    y700charge.reset(session.battery, ready, uptimeMs());
    IOLockWakeup(runtime.lock, &pdStop, false);
    IOLockUnlock(runtime.lock);
    publishCharge(uptimeMs());''')
    s = once(s, '    {"FirmwareChargeLimitUA", PbmChargeLimit, false},', '''    {"FirmwareChargeLimitUA", PbmChargeLimit, false},
    {"FirmwareChargeCtrlEnable", PbmChgCtrlEn, false},
    {"FirmwareChargeCtrlStartPct", PbmChgCtrlStart, false},
    {"FirmwareChargeCtrlEndPct", PbmChgCtrlEnd, false},
    {"LenovoChargingEnable", PbmLenovoChgEn, false},
    {"LenovoProtectionWindow", PbmLenovoBpNormal, false},
    {"LenovoProtectionWindowEu", PbmLenovoBpEu, false},''')
    s = once(s, 'static void sample(uint64_t now) {', '''#include "Worker.inc"
static void sample(uint64_t now) {''')
    s = once(s, '    ChargeView view{};', '''    ChargeView view{};
    view.limitHeld = y700charge.observedHold || y700charge.firmware.held;''')
    s = once(s, '    if (recheck) s.refresh = 0;', '    if (recheck) s.slowRefresh = s.refresh = 0;')
    # The generic cell supervisor that maintained cyclesKnown is absent from I.
    s = once(s, ' || !s.cyclesKnown;', ';')
    s = once(s, '    if (completed) sample(now);', '''    chargeStep(now, completed, recheck);
    if (completed) sample(now);''')
    s = once(s, '            if (sm8750_adsp_send(runtime.channel, bytes, n)) pagani_bm_timeout(&b);',
             '''            if ((b.set_in_flight && !currentChargeWrite(s)) ||
                sm8750_adsp_send(runtime.channel, bytes, n)) pagani_bm_timeout(&b);''')
    s = once(s, '                session.model.wake();', '''                session.model.wake();
                y700charge.wake();
                y700charge.discardBatch = session.battery.cursor < PbmFields;
                bzero(session.readAt, sizeof(session.readAt));
                refreshNow = true;''')
    s = once(s, '    if (ch) service->retain();', '''    if (ch) {
        service->retain();
        unsigned optIn = 0;
        if (PE_parse_boot_argn("elden-charge-ctrl", &optIn, sizeof(optIn)) && optIn == 1) {
            if (auto *root = IOService::getPMRootDomain())
                chargeNotifier = root->registerInterest(gIOGeneralInterest, chargeNotice, service, nullptr);
            y700charge.enabled = chargeNotifier != nullptr;
        }
        flag("EldenChargeCtrlEnabled", y700charge.enabled);
    }''')
    a = s.index('        // The worker returns to 5 V')
    z = s.index('    bool start(IOService *provider)', a)
    s = once(s, s[a:z], '''        erhaipower::chargeStop();
        if (erhaipower::chargeNotifier) {
            erhaipower::chargeNotifier->remove();
            erhaipower::chargeNotifier = nullptr;
        }
        IOService::stop(provider);
    }
    IOReturn setProperties(OSObject *properties) override {
        return erhaipower::chargeRequest(properties);
    }
''')
    return s


def includes(w):
    return [w, HERE, DUAL, POWER/'protocol', POWER, POWER/'Sm8750Power', POWER.parent/'dp']


def flags(w):
    return [item for inc in includes(w) for item in ('-I',inc)]


def prepare(w):
    for name in ('ErhaiPower.cpp','BatteryBattmgr.c','BatteryBattmgr.h','BatteryWire.h'):
        p = w/name
        assert p.resolve() == p and p.is_file() and p.stat().st_nlink == 1
    owner = w/'ErhaiPower.cpp'
    s = source(owner.read_text())
    codec.add(w, POWER)
    owner.write_text(s)


def compile_objects(w,k):
    from board import kernel
    from energy import abi, out
    from additions import check_calls
    target = k/'ErhaiPower'
    objects = json.loads((target/'objects.json').read_bytes())
    old = {}
    for stem in ('ErhaiPower','PowerSource','BatteryBattmgr'):
        obj = target/(stem+'.o')
        assert obj.resolve() == obj and obj.is_file() and obj.stat().st_nlink == 1
        assert objects.count('/build/native-kexts/ErhaiPower/'+obj.name) == 1
        old[stem] = abi(obj)
        staged = w/('Charge-'+obj.name)
        assert not staged.exists()
        if stem == 'BatteryBattmgr':
            sp.run(['/usr/bin/clang','-target','arm64e-apple-macosx26.0','-mkernel','-ffreestanding',
                    '-O2','-ffixed-x18','-mno-red-zone','-fno-jump-tables','-mgeneral-regs-only','-fno-builtin',
                    '-Wall','-Wextra','-Werror',*flags(w),'-c',w/'BatteryBattmgr.c','-o',staged], check=True)
        else:
            shutil.copyfile(obj, staged)
            kernel(w/(stem+'.cpp'),staged,includes(w))
            check_calls(staged)
        symbols = out('llvm-nm','-u',staged)
        assert ('_pagani_bm_set' in symbols) == (stem == 'ErhaiPower')
        if stem == 'ErhaiPower':
            assert '_y700_receive' in symbols and '_y700_port_status' in symbols
            assert 'clientHasPrivilege' in symbols
        exports, auth = abi(staged)
        before, prior_auth = old[stem]
        assert before == exports, (stem, before-exports, exports-before)
        assert auth == prior_auth, (stem, prior_auth-auth, auth-prior_auth)
        # ErhaiPower and PowerSource retain the existing IOKit static constructors.
        # The board model itself is constinit and cannot add a new dynamic one.
        if stem == 'BatteryBattmgr':
            assert b'__mod_init_func' not in staged.read_bytes()
        print('PASS charge ABI',stem,len(exports),'exports, new authenticated targets',auth-prior_auth)
    for stem in old:
        (w/('Charge-'+stem+'.o')).replace(target/(stem+'.o'))


def install(w,k):
    assert w.resolve() == w and k.resolve() == w/'native-kexts' and w != ROOT.parent/'work'
    assert b'Y700EstimatedInputMw' in (k/'ErhaiPower/PowerSource.o').read_bytes()
    prepare(w)
    compile_objects(w,k)


def verify(kc, *, object_test=False):
    for marker in (b'Y700FirmwareManagedPower', b'Y700EstimatedInputMw', b'Y700InputPort',
                   b'Y700 PAN: awaiting port 0', b'elden-charge-ctrl', b'elden-charge-mode',
                   b'elden-clear-fw-charge-ctrl', b'elden-clear-input-generation', b'EldenChargeCtrlEnabled', b'EldenChargeModeCode',
                   b'EldenFwCtrlClearAllowed', b'EldenFirmwareProtectionSource', b'EldenChargeThermalHeld',
                   b'EldenFwCtrlClearWritesFailed', b'EldenFwCtrlClearVerified', b'EldenOriginalFccUA',
                   b'EldenChargeWritePending', b'EldenChargeReadbackMismatch',
                   b'EldenChargeInputPort', b'EldenChargeInputGeneration', b'EldenFirmwareProbeComplete',
                   b'EldenChargeControlStatus', b'EldenChargeControlReady', b'Y700Charge: unresolved host hold at shutdown'):
        assert marker in kc, marker
    print('PASS', 'object markers' if object_test else 'linked kernel',
          'TB322FC charge observer, opt-in modes and explicit firmware control')
