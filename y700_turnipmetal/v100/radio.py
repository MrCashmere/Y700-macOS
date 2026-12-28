# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Ordinary station power transitions and BT TX/power timing. No firmware/association/authentication operations on a device."""
from pathlib import Path
import subprocess as sp
from keyboard import edit

W=Path('drivers/soc/wifi/Sm8750Wifi')
B=Path('drivers/soc/bluetooth')


def step(src):
    t=(src/W/'Sm8750Wifi.cpp').read_text(); i=t.index('  if (want && gPs.step == 0)')
    return t[i:t.index('\n  const ',i)]


def check(fc,s,out,cxx):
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
    # Add *only* the upstream started-frame invariant to FC's existing suite.
    # FC's setup cancellation, timeout and low-power-mode assertions remain.
    name='static void testFrameBegunBeforeSleepIsSentWhole()'
    upstream=(s/B/'tests/sleep_resume_host.cpp').read_text();start=upstream.index(name)
    case=upstream[start:upstream.index('\n}',start)+2]
    local=(fc/B/'tests/sleep_resume_host.cpp').read_text()
    local=edit(local,'int main()\n{',case+'\nint main()\n{\n  testFrameBegunBeforeSleepIsSentWhole();')
    (out/'bt-fc.cpp').write_text(local)
    sp.run(['python3','-B',fc/'drivers/soc/wifi/board-header.py',fc/'boards/erhai/board.toml',out/'ErhaiWifiBoard.h'],check=True)
    sp.run([cxx,*flags,'-I',out,'-I',fc/B,'-I',fc/B/'tests',out/'bt-fc.cpp','-o',out/'bt-fc'],check=True)
    sp.run([out/'bt-fc'],check=True)
