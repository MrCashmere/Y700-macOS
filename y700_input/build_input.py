#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Align ErhaiButtons in the v0.14.0 build with TB322FU's [input] pins."""
from pathlib import Path
import sys, tomllib, subprocess
here=Path(__file__).resolve().parent
sys.path.insert(0,str(here.parent/'y700_display'))
import build_display as display
from build_display import av

# Keep power on report bit 0. PON RESIN (bit 6 high) is volume down
# (report bit 2). PM8550 GPIO6 (bit 0 low) is volume up (report bit 1).
def buttons():
    pins=tomllib.loads((av.REPO/'boards/erhai/board.toml').read_text())['input']
    names=('pon_power_bit','pon_vol_up_bit','pon_vol_down_bit','gpio_vol_down_bit','gpio_vol_up_bit')
    assert tuple(pins[x] for x in names)==(0x80,0,0x40,0,1)
    path=display.k/'ErhaiButtons/ErhaiButtons.o'
    av.patch(path,'e503a3402ee0a56da7e8295e17fb1c579b3b089e4bebd744ecf74252f41d3ad6',{
        # Initial decode in start().
        0x1688:(0x53057d0a,0x53047d0a),0x168c:(0x121f014a,0x121e014a),
        0x1694:(0x331e012a,0x331f012a),0x1698:(0x521e014b,0x521f014b),
        # The same decode in poll(), before debounce.
        0x2a48:(0x53057d08,0x53047d08),0x2a4c:(0x121f0108,0x121e0108),
        0x2a50:(0x331e012a,0x331f012a),0x2a58:(0x521e0114,0x521f0114)})
    asm=subprocess.check_output(['llvm-objdump','-d','--no-show-raw-insn',path],text=True)
    text={' '.join(line.strip().split()).split(': ',1)[0]: ' '.join(line.strip().split()).split(': ',1)[1].split(' ;')[0]
          for line in asm.splitlines() if ': ' in ' '.join(line.strip().split())}
    for start,seq in [
        (0x1688,['lsr w10, w8, #4','and w10, w10, #0x4','orr w10, w10, w8, lsr #7',
                 'bfi w10, w9, #1, #1','eor w11, w10, #0x2']),
        (0x2a44,['lsr w10, w8, #7','lsr w8, w8, #4','and w8, w8, #0x4','bfi w10, w9, #1, #1',
                 'orr w8, w10, w8','eor w20, w8, #0x2'])]:
        for i,s in enumerate(seq):
            addr=f'{start+i*4:x}'
            assert text[addr]==s,(addr,text[addr],s)
    for p in range(256):
        for g in range(256):
            expected=int(bool(p&128)) | (2 if not g&1 else 0) | (4 if p&64 else 0)
            initial=(((p>>4)&4)|(p>>7)|((g&1)<<1))^2
            poll=((p>>7)|((g&1)<<1)|((p>>4)&4))^2
            assert initial==poll==expected
    print('PASS ErhaiButtons start/poll ARM64 and 65536 PMIC samples')

if __name__=='__main__':display.build(buttons,here/'candidate')
