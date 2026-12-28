# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Port the 1.0 pending-off cancellation without replacing FC's UsbSleep policy."""
import subprocess as sp
from pathlib import Path

D=Path('drivers/soc/usb/Sm8750Dwc3')
HEAD='7fd1e81b41c9795f7cb82776fdac843db0c66813'


def local(root,name):
    return sp.check_output(['git','--no-replace-objects','-C',root,'show',HEAD+':y700-macos/'+str(D/name)]).decode()


def once(text,old,new):
    if text.count(old)!=1: raise ValueError('unexpected fixed USB source')
    return text.replace(old,new)


def stage(root,s,out):
    out.mkdir()
    unit='Sm8750Dwc3.cpp'
    board=local(root,unit)
    soc=(s/D/unit).read_text()
    old='if (gSleep.state() == SleepState::awake) {   // the power tree\'s first on\n'
    contract='if (gSleep.state() == SleepState::awake) {   // the power tree\'s first on, or an off the USB thread has not come to\n    gSleepAsk = kAskNone;\n'
    if soc.count(contract)!=1: raise ValueError('upstream on/off contract changed')
    # Preserve FC's three-argument keep/configured/IRQ behavior (not the
    # OnePlus one-argument off(), tuning, owner or port mapping).
    result=once(board,old,contract)
    (out/unit).write_text(result)
    for name in ('UsbSleep.h','Sm8750UsbHw.h'):
        (out/name).write_text(local(root,name))
    return out/unit


def exercise(root,s,out,folder,cxx):
    src=(out/'Sm8750Dwc3.cpp').read_text()
    start=src.index('enum : uint32_t { kAskNone')
    end=src.index('\n',src.index('uint32_t gSleepAsk',start))
    method=src.index('IOReturn Sm8750Dwc3::setPowerState(')
    endfn=src.index('\n}',method)+2
    (folder/'usb-sleep-ask.inc').write_text(src[start:end]+'\n'+src[method:endfn]+'\n')
    test=(s/D/'tests/usb_sleep_ask_host.cpp').read_text()
    # Three FC inputs, with no configured gadget or IRQ in this scenario.
    test=once(test,'gSleep.off(true);','gSleep.off(true, false, false);')
    (folder/'ask.cpp').write_text(test)
    flags=['-std=c++20','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all']
    sp.run([cxx,*flags,'-I',folder,'-I',out,folder/'ask.cpp','-o',folder/'ask'],check=True)
    sp.run([folder/'ask'],check=True)
