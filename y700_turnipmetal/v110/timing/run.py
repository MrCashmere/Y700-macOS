# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Stage and replay optional FC volume direction. No board/default/daemon modification."""
import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import re
import shutil
import subprocess as sp
import sys
import tarfile
import tempfile
import tomllib

HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[2]
BASE='906b98e8ef53942a0c8327462468a59d0e1dc6d0'
UP='7e6ee045c7da64aacc8f24fb7ec8e6a7ea2e34e0'
DRIVER='y700-macos/drivers/board/erhai/input/ErhaiButtons'
COMMON='y700-macos/drivers/common'
EXPECTED={'pon_ppid':0x013,'pon_power_bit':0x80,'pon_vol_up_bit':0,'pon_vol_down_bit':0x40,
          'gpio_ppid':0x18d,'gpio_vol_down_bit':0,'gpio_vol_up_bit':1}
PROFILE={'fixed':0,'0,90':3,'90,180':6,'180,270':12,'0,270':9}
def git(root,*args):return sp.check_output(['git','--no-replace-objects','-C',root,*args])
def edit(s,b,a):
    if s.count(b)!=1:raise ValueError('unknown or ambiguous FC production site: '+b[:60])
    return s.replace(b,a)
def read_fixed(repo,p):return git(repo,'show',BASE+':'+p)
def stage(repo,up,root,mask):
    if git(up,'rev-parse','HEAD').decode().strip()!=UP or git(up,'status','--porcelain'):
        raise ValueError('need clean official system 1.1.0')
    ref=git(up,'show','eab7b85ccc8e548d4d5722307e09a2b97501ba13:drivers/soc/input/ErhaiButtons/Buttons.h').decode()
    touch=read_fixed(repo,'y700-macos/drivers/board/erhai/touch/Nt36536.cpp').decode()
    daemon=read_fixed(repo,'y700-macos/drivers/soc/sensors/Sm8750Rotate/daemon/sm8750-rotated.m').decode()
    if ('setProperty(PAT_PROPERTY, degrees, 32)' not in touch or
        'gTouch = {"ErhaiTouchHID",' not in daemon):
        raise ValueError('unrecognized FC display-angle publication')
    latest=git(up,'show','HEAD:drivers/soc/input/ErhaiButtons/Buttons.h').decode()
    if 'releasePending' not in ref or 'struct VolumeKeys' not in ref or 'struct VolumeKeys' not in latest or 'void latch(' not in latest:raise ValueError('expected upstream direction contract')
    archive=git(repo,'archive',BASE,'--',DRIVER,'LICENSE','NOTICE',
        COMMON+'/include/Sm8750SpmiObserver.h', COMMON+'/include/Sm8750Spmi.h', COMMON+'/include/TouchRotation.h',
        COMMON+'/irq/Sm8750Irq.h')
    with tarfile.open(fileobj=io.BytesIO(archive)) as tar:
        if any(not(m.isfile() or m.isdir()) for m in tar):raise ValueError('non-regular source')
        tar.extractall(root,filter='data')
    src=root/DRIVER
    original=(src/'ErhaiButtons.cpp').read_text()
    if hashlib.sha256(original.encode()).hexdigest()!='3ea43c71aabd2e529c6b9fc14af64869453dfd6ab28670e9e4f1823a29b52a9b':
        raise ValueError('FC input sample drift')
    board=tomllib.loads(read_fixed(repo,'y700-macos/boards/erhai/board.toml').decode())['input']
    if board!=EXPECTED:raise ValueError('not the known FC electrical key map')
    (src/'ErhaiInputBoard.h').write_text('#pragma once\n'+'\n'.join(f'#define ERHAI_INPUT_{k.upper()} {v:#x}u' for k,v in board.items())+'\n')
    (src/'VolumeProfile.h').write_text(f'''// Explicit source-only experiment; fixed=0 preserves FC defaults.
#pragma once
constexpr uint8_t kFcVolumeSwapMask = {mask};
static_assert(erhaibuttons::VolumeDirection::validMask(kFcVolumeSwapMask));
''')
    shutil.copyfile(HERE/'VolumeDirection.h',src/'VolumeDirection.h')
    patched=edit(original,'#include "Buttons.h"', '#include "Buttons.h"\n#include "VolumeDirection.h"\n#include "VolumeProfile.h"\n#include "TouchRotation.h"')
    patched=edit(patched,'  Debounce fFilter;','  Debounce fFilter;\n  VolumeDirection fVolume{kFcVolumeSwapMask};')
    # Match the service class already looked up by the FC rotation daemon,
    # not the OnePlus board service names. Read only, at new press group.
    lookup='''static uint64_t fcPanelRotation()
{
  OSDictionary *match = IOService::serviceMatching("ErhaiTouchHID");
  IOService *touch = match ? IOService::copyMatchingService(match) : nullptr;
  OSSafeReleaseNULL(match);
  OSObject *value = touch ? touch->copyProperty(PAT_PROPERTY) : nullptr;
  OSSafeReleaseNULL(touch);
  OSNumber *angle = OSDynamicCast(OSNumber, value);
  const uint64_t degrees = angle ? angle->unsigned64BitValue() : UINT64_MAX;
  OSSafeReleaseNULL(value);
  return degrees;
}
'''
    mark='  const uint8_t down = fFilter.update(valid, valid ? decodeKeys(pon, gpio) : 0, nowMs());'
    match='void ErhaiButtons::poll()'
    patched=edit(patched,match,lookup+'\n'+match)
    patched=edit(patched,mark,mark+'\n  const uint8_t mapped = fVolume.map(down, fDown, fSent, fcPanelRotation);')
    patched=edit(patched,'fPower.report(down, kKeysAll)','fPower.report(mapped, kKeysAll)')
    (src/'ErhaiButtons.cpp').write_text(patched)
    # Fix only the historical host test's incorrect FC board expectation.
    p=src/'tests/buttons_host.cpp';s=p.read_text()
    s=edit(s,'''  CHECK(decodeKeys(0x40, 0x01) == kKeyVolumeUp);     // RESIN is volume up on this board
  CHECK(decodeKeys(0x00, 0x00) == kKeyVolumeDown);   // PM8550 GPIO6, active low''','''  CHECK(decodeKeys(0x40, 0x01) == kKeyVolumeDown);   // FC RESIN
  CHECK(decodeKeys(0x00, 0x00) == kKeyVolumeUp);     // FC GPIO6
  for (unsigned pon=0; pon<256; ++pon) for (unsigned gpio=0; gpio<256; ++gpio) {
    const uint8_t want = (pon & 0x80 ? kKeyPower : 0) | (pon & 0x40 ? kKeyVolumeDown : 0) |
                         (!(gpio & 1) ? kKeyVolumeUp : 0);
    CHECK(decodeKeys(uint8_t(pon), uint8_t(gpio)) == want);
  }''')
    p.write_text(s)
    return src,original,patched

def replay(root,src,original,patched,work):
    # Actual report expressions from both versions, and actual map call;
    # the sender records fSent only after acknowledgement as in FC.
    oldreport=re.search(r'const uint8_t report = (fPower.report\(down, kKeysAll\));',original).group(1)
    newreport=re.search(r'const uint8_t report = (fPower.report\(mapped, kKeysAll\));',patched).group(1)
    mapping=re.search(r'const uint8_t mapped = (fVolume.map\(down, fDown, fSent, fcPanelRotation\));',patched).group(1)
    lookup=re.search(r'static uint64_t fcPanelRotation\(\)\n\{.*?\n\}',patched,re.S).group(0)
    test=(HERE/'replay.cpp').read_text()
    for k,v in [('OLDREPORT',oldreport),('NEWREPORT',newreport),('MAP',mapping),('LOOKUP',lookup)]:
        test=test.replace('/*'+k+'*/',v)
    (work/'replay.cpp').write_text(test)
    opts=[os.environ.get('CXX','c++'),'-std=c++20','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all']
    if sys.platform.startswith('linux'):opts+=['-fno-pie','-no-pie']
    includes=['-I',src,'-I',root/COMMON/'include','-I',root/COMMON/'irq']
    for file,name in [(work/'replay.cpp','replay'),(src/'tests/buttons_host.cpp','buttons')]:
        sp.run([*opts,*includes,file,'-o',work/name],check=True)
    data=json.loads(sp.check_output([work/'replay'],text=True))
    data['existing_button_host']=sp.check_output([work/'buttons'],text=True).strip()
    data['raw_key_samples']=65536
    return data

def run(a):
    dest=a.out.resolve()
    if dest.exists() or a.out.is_symlink() or any(dest.is_relative_to(p.resolve()) for p in (a.source,a.system)):
        raise ValueError('new output outside checkouts required')
    with tempfile.TemporaryDirectory(prefix='fc-input-direction-',dir=dest.parent) as temp:
        work=Path(temp);root=work/'source';root.mkdir()
        src,old,new=stage(a.source,a.system,root,PROFILE[a.swap_profile])
        result=replay(root,src,old,new,work)
        report={'status':'source-only', 'base':BASE,'system_reference':UP,'profile':a.swap_profile,
                'physical_orientation_verified':False,'target_linked':False,'hardware_tested':False,**result,
                'files':{p.relative_to(root).as_posix():hashlib.sha256(p.read_bytes()).hexdigest()
                         for p in sorted(root.rglob('*')) if p.is_file()}}
        (root/'direction-replay.json').write_text(json.dumps(report,indent=2,sort_keys=True)+'\n')
        if dest.exists() or dest.is_symlink():raise ValueError('output appeared')
        root.rename(dest)
    print(json.dumps({k:v for k,v in report.items() if k!='files'},indent=2))

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--source',type=Path,default=ROOT)
    p.add_argument('--system',type=Path,required=True)
    p.add_argument('--out',type=Path,required=True)
    p.add_argument('--swap-profile',choices=PROFILE,default='fixed',help='fixed: unchanged; nondefault requires physically confirmed board calibration')
    run(p.parse_args())
