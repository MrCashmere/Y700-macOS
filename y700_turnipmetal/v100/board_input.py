# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""FC buttons: actual board is not the OnePlus volume orientation."""
from pathlib import Path
import subprocess as sp
import tomllib

BASE='7fd1e81b41c9795f7cb82776fdac843db0c66813'
DIR=Path('y700-macos/drivers/board/erhai/input/ErhaiButtons')


def test(root,out,cxx):
    root=root.resolve()
    out=out.resolve();out.mkdir(parents=True,exist_ok=False)
    def raw(p):return sp.check_output(['git','-C',root,'show',BASE+':'+str(p)]).decode()
    fc=tomllib.loads(raw(Path('y700-macos/boards/erhai/board.toml')))['input']
    expected={'pon_ppid':0x013,'pon_power_bit':0x80,'pon_vol_up_bit':0,'pon_vol_down_bit':0x40,
              'gpio_ppid':0x18d,'gpio_vol_down_bit':0,'gpio_vol_up_bit':1}
    if fc!=expected:raise ValueError('need a new independently verified FC button map')
    # Header from the existing fixed FC board, not guessed from upstream.
    (out/'ErhaiInputBoard.h').write_text('#pragma once\n'+'\n'.join(
        f'#define ERHAI_INPUT_{k.upper()} {v:#x}u' for k,v in fc.items())+'\n')
    src=raw(DIR/'tests/buttons_host.cpp')
    old='''  CHECK(decodeKeys(0x40, 0x01) == kKeyVolumeUp);     // RESIN is volume up on this board
  CHECK(decodeKeys(0x00, 0x00) == kKeyVolumeDown);   // PM8550 GPIO6, active low'''
    new='''  CHECK(decodeKeys(0x40, 0x01) == kKeyVolumeDown);   // FC RESIN: volume down
  CHECK(decodeKeys(0x00, 0x00) == kKeyVolumeUp);     // FC GPIO6: volume up (active low)
  for (unsigned pon=0; pon<256; ++pon) for (unsigned gpio=0; gpio<256; ++gpio) {
    const uint8_t held = (pon & 0x80 ? kKeyPower : 0) |
                         (pon & 0x40 ? kKeyVolumeDown : 0) |
                         (!(gpio & 1) ? kKeyVolumeUp : 0);
    CHECK(decodeKeys(uint8_t(pon), uint8_t(gpio)) == held);
  }'''
    if src.count(old)!=1:raise ValueError('unexpected FC stale test')
    # Keep the original BSD notice, all PMIC/debounce/HID/power tests and the
    # existing driver implementation; just correct the incorrect board oracle.
    (out/'buttons_host.cpp').write_text(src.replace(old,new))
    sp.run([cxx,'-std=c++20','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I',root/DIR,'-I',root/'y700-macos/drivers/common/include','-I',root/'y700-macos/drivers/common/irq',
            '-I',out,out/'buttons_host.cpp','-o',out/'buttons'],check=True)
    sp.run([out/'buttons'],check=True)
    print('PASS FC physical key decode model: all 65536 raw key samples; original debounce/HID tests preserved')
