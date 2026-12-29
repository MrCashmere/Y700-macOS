# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Ordinary station power transitions and BT TX/power timing. No firmware/association/authentication operations on a device."""
from pathlib import Path
import json
import os
import tomllib
import strictlog
import subprocess as sp
import fc_radio

W=Path('drivers/soc/wifi/Sm8750Wifi')
B=Path('drivers/soc/bluetooth')


def step(src):
    t=(src/W/'Sm8750Wifi.cpp').read_text(); i=t.index('  if (want && gPs.step == 0)')
    return t[i:t.index('\n  const ',i)]


def check(fc,s,out,cxx,bt):
    # Keep FC's exact power-state logic if the pinned source already agrees.
    f=step(fc);u=step(s)
    if f!=u: raise ValueError('Wi-Fi station DTIM programming differs; review before porting')
    src=out/'dtim.cpp'
    src.write_text('''// Source excerpt: both fixed SoC/FC Sm8750Wifi.cpp, see original SPDX/NOTICE.
#include <cassert>
#include <cstdio>
struct WmiWriter{}; struct { unsigned step; } gPs;
struct { struct{unsigned vdevId;} options; } gLink{{7}};struct{unsigned psIdleMs;}gArgs{60};
int gL8Out[16]; enum{ kWmiVdevParamDtimPolicy=11,kWmiDtimPolicyStick=12,kWmiStaPsParamInactivityTime=14,kWmiStaPsOn=15,kWmiStaPsOff=16 };
static int assocBuildVdevSetParam(WmiWriter&,int*,unsigned,unsigned id,int param,int value){
  assert(id==7 && param==kWmiVdevParamDtimPolicy && value==kWmiDtimPolicyStick);return 1;}
static int assocBuildStaPsParam(WmiWriter&,int*,unsigned,unsigned id,int param,int value){
  assert(id==7 && param==kWmiStaPsParamInactivityTime && value==60);return 2;}
static int assocBuildPowersaveMode(WmiWriter&,int*,unsigned,unsigned id,int value){
  assert(id==7);return value==kWmiStaPsOn?3:4;}
static int packet(unsigned want,unsigned phase){ gPs.step=phase;WmiWriter w;int n=0;
'''+f+'''
return n;}
int main(){assert(packet(1,0)==1 && packet(1,1)==2 && packet(1,2)==3);
for(unsigned phase=0;phase<3;phase++)assert(packet(0,phase)==4);
puts("PASS identical fixed Wi-Fi power path: DTIM stick, inactivity then PS on; PS off directly (command selection, no radios)");}
''')
    flags=['-std=c++20','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all']
    sp.run([cxx,*flags,src,'-o',out/'dtim'],check=True);sp.run([out/'dtim'],check=True)
    # Both the actual FC runtime caller and actual portSend now use the same
    # FC policy. A model compiled against the old header is not sufficient.
    fc_radio.prepare_test(bt,out/'bt-fc.cpp',Path(__file__).with_name('bt-frame.inc'))
    sp.run(['python3','-B',fc/'drivers/soc/wifi/board-header.py',fc/'boards/erhai/board.toml',out/'ErhaiWifiBoard.h'],check=True)
    sp.run([cxx,*flags,'-I',out,'-I',bt,'-I',bt/'tests',out/'bt-fc.cpp','-o',out/'bt-fc'],check=True)
    sp.run([out/'bt-fc'],check=True)

    # Every original FC Bluetooth suite, but against the staged candidate
    # source. No call to an actual controller, user device or firmware image.
    root=bt.parents[2]
    sp.run(['python3', '-B', Path(__file__).resolve().parents[2]/'y700_ci/test_bt_worker.py', root], check=True)
    manifest=tomllib.loads((root/'tests/host-tests.toml').read_text())['test']
    names=['bluetooth-hci-shim','bluetooth-h4-att-mtu-replay','bluetooth-h4-decoder-replay',
           'bluetooth-uart-irq','bluetooth-nvm','bluetooth-host','bluetooth-sleep-resume','bluetooth-bringup']
    results={}
    for name in names:
        recipe,=[x['run'] for x in manifest if x['name']==name]
        target=out/name;target.mkdir()
        results[name]=strictlog.execute(['bash','-eo','pipefail','-c',recipe],out/(name+'.log'),cwd=root,
            env=dict(os.environ,OUT=str(target),PYTHONDONTWRITEBYTECODE='1'),timeout=300)
        print(name,results[name],flush=True)
        (out/'bluetooth-suites.json').write_text(json.dumps(results,indent=2)+'\n')
    if any(x['status']!='PASS' for x in results.values()):raise RuntimeError('FC Bluetooth suite failed')
