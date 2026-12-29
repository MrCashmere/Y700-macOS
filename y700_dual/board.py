# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build the E combined board's USB and GLINK owners from pinned sources."""
import json, os, subprocess as sp, sys, tomllib
from pathlib import Path

here=Path(__file__).resolve().parent
repo=here.parent/'y700-macos'
drivers=repo/'drivers'
soc=drivers/'soc'
power=soc/'power'
usb=soc/'usb/Sm8750Dwc3'
board=tomllib.loads((repo/'boards/erhai/board.toml').read_text())

def edit(s,old,new):
    if s.count(old)!=1: raise ValueError('source mismatch: '+old)
    return s.replace(old,new)

def span(s,left,right,new):
    i=s.index(left)
    j=s.index(right,i+len(left))
    return edit(s,s[i:j],new)

def kernel(source,obj,includes):
    sdk=Path(os.environ.get('Y700_SDK') or sp.check_output(['xcrun','--show-sdk-path'],text=True).strip())
    headers=sdk/'System/Library/Frameworks/Kernel.framework/Headers'
    args=['/usr/bin/clang++','-target','arm64e-apple-macosx26.0','-std=c++20','-mkernel',
          '-fapple-kext','-fno-c++-static-destructors','-O2','-ffreestanding','-ffixed-x18','-mno-red-zone',
          '-fno-jump-tables','-fno-exceptions','-fno-rtti','-mgeneral-regs-only','-fno-builtin',
          '-DKERNEL','-DKERNEL_BUILD','-DKERNEL_PRIVATE','-D__APPLE_API_PRIVATE','-D__APPLE_API_UNSTABLE',
          '-D__APPLE_API_OBSOLETE','-D__APPLE_API_EVOLVING','-isystem',headers,
          '-include',here.parent/'y700_dp/KernelTarget.h','-Wno-sign-conversion','-Wno-shorten-64-to-32',
          '-Wno-implicit-int-conversion','-Wno-shadow','-D__MACTYPES__']
    for inc in [*includes,drivers/'common/include']:
        args.extend(['-I',inc])
    def exports():
        return {line.split()[-1] for line in sp.check_output(['llvm-nm','-gU',obj],text=True).splitlines() if line}
    before=exports()
    sp.run([*args,'-c',source,'-o',obj],check=True)
    missing=before-exports()
    if missing: raise ValueError(f'{obj.name} missing exports {missing}')

def dwc(w,k):
    # Public Kernel.framework omits the msgbuf definition (XNU bsd/sys/msgbuf.h),
    # and only forward declares selinfo. The pinned object provides two adjacent
    # 56-byte selector slots. Only the kernel dereferences the opaque slots.
    obj=k/'Sm8750Dwc3/Sm8750Dwc3.o'
    syms=sp.check_output(['llvm-nm','-n',obj],text=True).splitlines()
    slots=[int(l.split()[0],16) for l in syms if l.endswith(('gSelReadE','gSelWriteE'))]
    assert len(slots)==2 and slots[1]-slots[0]==56
    compat=w/'IOKit/hid'
    compat.mkdir(parents=True,exist_ok=True)
    # The public IOHIDDevice header includes the private key list. This
    # translation unit uses only kIOHIDBuiltInKey from the public key list.
    (compat/'IOHIDPrivateKeys.h').write_text('#pragma once\n')
    (w/'ErhaiUsbRepeater.inc').write_text(''.join(
        f'{{0x{r:02x},0x{v:02x}}},\n' for r,v in board['usb']['repeater']['tuning']))
    sp.run([sys.executable,'-B',soc/'wifi/board-header.py',repo/'boards/erhai/board.toml',w/'ErhaiWifiBoard.h'],check=True)
    s=(usb/'Sm8750Dwc3.cpp').read_text()
    s=edit(s,'#include <sys/msgbuf.h>','''struct msgbuf { int msg_magic, msg_size, msg_bufx, msg_bufr; char *msg_bufc; };
extern "C" msgbuf *msgbufp;
struct alignas(8) selinfo { unsigned char storage[56]; };
extern "C" kern_return_t clear_wait(thread_t, wait_result_t);''')
    # Only handoffRelease(). Never make the core available to xHCI if
    # DSTS.DEVCTRLHLT did not assert. Keep the boot/recovery path separate.
    s=edit(s,'  const bool halted = gGadget.halt(100);','''  const bool halted = y700Quiesce(gGadget);
  gHal.note("Y700 handoff: quiesced=%u DSTS=%08x events=%08x", halted, gHal.rd(DSTS), gHal.rd(GEVNTCOUNT));''')
    s=edit(s,'#include "Dwc3Gadget.h"','#include "Dwc3Gadget.h"\n#include "Quiesce.h"')
    # Only the release/reclaim tuning changes. Leave the original cold
    # start, recovery and debug-device initialization paths alone.
    s=edit(s,'#include "Quiesce.h"','''#include "Quiesce.h"
#include "Ptn3222.h"
extern "C" { unsigned y700_se5_active=0; }''')
    # A cold restart can reset the glue while UsbSleep still says awake.
    # Fence just the snapshot, never hold gSleepLock over reset or recovery.
    s=edit(s,'bool gResumeReady = true;', '''bool gResumeReady = true;
bool y700DpReadable;
void y700DpPermit(bool ready)
{
  IOLockLock(gSleepLock);
  y700DpReadable = ready;
  IOLockUnlock(gSleepLock);
}''')
    s=edit(s,'  } else if (ask == kAskOn) {','''  } else if (ask == kAskOn) {
    y700DpReadable = false;''')
    s=edit(s,'  const bool usable = gResumeReady && gSleep.coreUsable();',
           '''  if (ask == kAskOn) y700DpReadable = gResumeReady;
  const bool usable = gResumeReady && gSleep.coreUsable();''')
    s=edit(s,'        const bool ok = coldRestart(sim, why);','''        y700DpPermit(false);
        const bool ok = coldRestart(sim, why);
        y700DpPermit(ok);''')
    s=edit(s,'        gRunning = true;\n        handoffSet(kHoDevice);',
           '        gRunning = true;\n        y700DpPermit(true);\n        handoffSet(kHoDevice);')
    s=edit(s,'  if (gArgs.handoff) handoffSet(kHoDevice);\n  gRunning = true;',
           '  if (gArgs.handoff) handoffSet(kHoDevice);\n  gRunning = true;\n  y700DpPermit(true);')
    s+='''
// DP worker only. Sample the shared glue without a role-specific core
// access, a new mapping, a clock vote or a wait on the handoff lock.
extern "C" uint32_t y700_dp_usb_config(void)
{
  using namespace sm8750hw;
  if (!gSleepLock || !IOLockTryLock(gSleepLock)) return ~0u;
  uint32_t result = ~0u;
  const auto state = __atomic_load_n(&gHandoffState, __ATOMIC_ACQUIRE);
  if (y700DpReadable && gSleep.state() == SleepState::awake && gSleepAsk == kAskNone &&
      (state == kHoDevice || state == kHoReleased || state == kHoOff) &&
      gGccUsb.va && gQs.va && !(gcc(kGccUsb30Bcr) & 1u) &&
      !(gcc(kGccUsb30Gdsc) & kGdscSwCollapse) && glueClocked() &&
      !((gcc(kGccUsb30Sleep) | gcc(kGccUsb30MockUtmi)) & kCbcrClkOff)) {
    result = rd32(gQs.va + kQsGeneralCfg);
    if (__atomic_load_n(&gHandoffState, __ATOMIC_ACQUIRE) != state) result = ~0u;
  }
  IOLockUnlock(gSleepLock);
  return result;
}
'''
    s=span(s,"// The repeater's tuning while the controller is lent:",'bool handoffRelease()', '''
y700::Se5Device ptnBus{};
y700::Ptn3222 ptn{};
void repeaterMode(bool host)
{
  // Tuning is optional. On an unknown revision or a busy shared bus
  // leave the inherited PHY untouched and continue the USB2 handoff.
  const auto result=ptn.switchMode(ptnBus,host);
  gHal.note("Y700 PTN3222: host=%u id=%02x result=%u failed-reg=%02x restore-mask=%x",
            unsigned(host),unsigned(ptn.id),unsigned(result),unsigned(ptn.failedReg),ptn.dirty);
}

''')
    # Publish the parent once, after it has joined the power plane.
    s=edit(s,'      registerService();\n    }\n  }\n  // sm8750-usb-net=', '    }\n  }\n  // sm8750-usb-net=')
    s=edit(s,'      if (!gArgs.hid) registerService();   // the HID path registered it already','')
    s=edit(s,'    if (!gArgs.hid && !gArgs.net) registerService();   // the HID and network paths registered it already','')
    s=edit(s,'       sm8750power::join(this));','''       sm8750power::join(this));
  if (gArgs.hid || gArgs.net || gArgs.handoff) registerService();''')
    for key,short in [('sm8750-usb-handoff','yuh'),('sm8750-usbhost-handoff','yhh'),
                      ('sm8750-usb-trace','yut'),('sm8750-usb-net-txflow','ynt')]:
        name='bootArg("'+key+'"'
        assert s.count(name)==(2 if short=='yuh' else 1),key
        s=s.replace(name,'bootArg("'+short+'"')
    path=w/'Y700Dwc.cpp'
    path.write_text(s)
    kernel(path,obj,[w,here,usb,soc/'bluetooth',power/'Sm8750Power',soc/'usb/host/Sm8750UsbHost',
                     *(drivers/'common'/p for p in ('log','hid','smmu','rpmh','spmi','irq'))])
    print('PASS Y700 DWC3 endpoint shutdown, parent registration and E boot flags')


def stage_supply(w):
    import power_telemetry
    power_telemetry.prepare(w)
    cfg=board['power']
    assert cfg['ucsi_connector']==1
    (w/'ErhaiPowerBoard.h').write_text(
        f'#define ERHAI_PMIC_CHANNEL {json.dumps(cfg["glink_channel"])}\n'
        '#define ERHAI_UCSI_CONNECTOR 1\n')
    s=(power/'ErhaiPower.cpp').read_text()
    s=edit(s,'#include "UsbcPan.h"','''#include "Y700Pan.h"
extern "C" int y700_receive(Sm8750ChargeContract *, uint64_t, const uint8_t *, uint32_t);
extern "C" void y700_port_status(unsigned,unsigned);''')
    s=edit(s,'sm8750_contract_receive(&c, now, f.bytes, f.size)','y700_receive(&c, now, f.bytes, f.size)')
    s=edit(s,'bool known = sm8750_contract_fresh(&c, now);',
           'bool known = y700Input(session.battery,c,now).contractKnown;')
    s=edit(s,'    bzero(&session, sizeof(session));','''    bzero(&session, sizeof(session));
    y700_pan_reset();
    y700_port_status(1,0);
    y700_port_status(2,0);''')
    s=edit(s,'        uint8_t pending = s.port.pending;\n        uint8_t enable = s.port.enable;',
           '        const UsbcPanState saved = s.port;')
    s=edit(s,'            s.port.in_flight = 0;\n            s.port.pending = pending;\n            s.port.enable = enable;',
           '            s.port = saved;')
    s=edit(s,'            sm8750_port_publish(f.bytes, f.size);','''            sm8750_port_publish(f.bytes, f.size);
            session.refresh = 0;
            IOLog("Y700 PAN: port=%u size=%u seq=%u\\n", unsigned(f.bytes[12]), f.size, sm8750_port_seen());''')
    # PBM property writes, including OTG boost and private PD controls, belong
    # to a different board. The PMIC firmware owns the power paths here.
    s=edit(s,'sm8750_contract_allow_firmware_pdos(&session.contract, 1);',
           'sm8750_contract_allow_firmware_pdos(&session.contract, 0);')
    s=span(s,'    } else if (pbat_le32(f.bytes+8) == ERHAI_READ_PDOS)', '    } else {\n        PbmState &b','')
    s=span(s,'        // A sink on the port wants VBUS','        if (!responses','')
    s=span(s,'    const ChargeModel &m = session.model;', '    bool valid = publish(','''    const auto in = y700Input(b,session.contract,now);
    number("ExternalOnline",in.online);
    number("Y700InputPort",in.port);
    number("VBUSMicrovolts",in.mv*1000u);
    number("IBUSMicroamps",in.ma*1000u);
    number("USBCurrentMaxUA",in.maxMa*1000u);
    static unsigned prevPort = ~0u;
    if (prevPort != in.port) {
        prevPort=in.port;
        IOLog("Y700 supply: input=%u measured=%umV %umA data=%u\\n",in.port,in.mv,in.ma,unsigned(session.contract.connector));
    }
    ChargeView view{};
''')
    s=edit(s,'    {"ExternalOnline", PbmUsbOnline, false},','''    {"LongPortOnline", PbmUsbOnline, false},
    {"ShortPortOnline", PbmWlsOnline, false},
    {"ShortPortVoltageUV", PbmWlsVoltage, false},
    {"ShortPortCurrentUA", PbmWlsCurrent, true},
    {"ShortPortCurrentMaxUA", PbmWlsCurrentMax, false},''')
    s=edit(s,'    runtime.service->removeProperty("NetChargeCurrentUA");','''    runtime.service->removeProperty("NetChargeCurrentUA");
    runtime.service->removeProperty("Y700InputPort");
    runtime.service->removeProperty("ExternalOnline");''')
    s=span(s,'static Facts facts(uint64_t now) {','static void pump(uint64_t now) {','')
    s=edit(s,'static Facts facts(uint64_t now);','')
    s=edit(s,'static bool usbDecided;','')
    s=edit(s,'    charge(now);','')
    s=span(s,'        // Online, the cell supervisor', '        if (slow) s.slowRefresh', '''        s.refresh = now + 5000;
''')
    s=span(s,'    /* If UCSI lacks GET_PDOS','        unsigned n = sm8750_contract_next', '    {\n')
    s=edit(s,'    if (!s.readingPdos && (!verify || s.attemptedPdos)) {','    {')
    s=span(s,'    unsigned bootLimit = 0;', '    flag("ChargerServiceReady", false);','''    chargeState = packSmcChargeState(0,0);
    runtime.service = service;
    flag("Y700FirmwareManagedPower",true);
''')
    s=span(s,'static void storeChargeLimit(', 'extern "C" void erhai_power_pump_sync', '')
    s=edit(s,'    return erhaipower::setSmcChargeLimit(percent, flags);','    return false;')
    s=span(s,'        if (r.suspend) __atomic_store_n(', '    }\n    bool start(IOService *provider)', '        return kIOReturnUnsupported;\n')
    s=edit(s,'static bool inputSuspend;','')
    s=edit(s,'static IOPMDriverAssertionID awake;', '')
    # Leave the last committed USB role in place while a command-complete
    # bell is being resolved. This snapshot never authorizes charging.
    s=edit(s,'            observation = sm8750_usbc_observe(&session.contract, true, ready, now);',
           '            observation = y700_data_view(&session.contract, ready, now);')
    s=edit(s,'#include "UsbcObservation.h"', '#include "DataView.h"')
    s=edit(s,'    __atomic_store_n(word, UsbcPresence::next(*word, c.status_valid, c.connected), __ATOMIC_RELEASE);',
           '''    if (c.status_valid || !c.linked || c.quarantined || !c.initialized)
        __atomic_store_n(word, UsbcPresence::next(*word, c.status_valid, c.connected), __ATOMIC_RELEASE);''')
    (w/'ErhaiPower.cpp').write_text(s)
    return s


def supply(w,k,cc,opts):
    stage_supply(w)
    include=[w,here,power/'protocol',power,power/'Sm8750Power']
    target=k/'ErhaiPower'
    for f in ('ErhaiPower','PowerSource'):
        kernel(w/(f+'.cpp'),target/(f+'.o'),include)
    for f,dst in [(w/'BatteryBattmgr.c','BatteryBattmgr.o'),(here/'Y700Events.c','PortEvents.o')]:
        cc(f,target/dst,opts+[x for inc in include for x in ('-I',inc)])
    symbols=sp.check_output(['llvm-nm','-u',target/'ErhaiPower.o'],text=True)
    assert '_y700_receive' in symbols and '_pagani_bm_set' not in symbols
    print('PASS Y700 two-port telemetry / firmware-owned charge / queued PAN ACK')
