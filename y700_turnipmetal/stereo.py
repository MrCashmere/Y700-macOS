# SPDX-License-Identifier: BSD-2-Clause-Patent
"""The I object retains the upstream filename but implements two AW88461s."""
import json
from pathlib import Path
import subprocess as sp
import tempfile
from display import ROOT, HERE, once

MODULE = 'ErhaiAudio'
OBJECT = 'Aw88261.o'
MARKERS = (b'Y700Amp: AW88461 stereo IDs 2308/2308, both profiles verified',
           b'Y700Amp: MI2S secondary 121-124 active', b'Y700Amp: startup aborted, muted',
           b'Y700Amp: stereo running, gain code %u')


def verify(data):
    if any(data.count(tag) != 1 for tag in MARKERS) or any(
            tag in data for tag in (b'Y700Amp: read ID port=', b'ErhaiAudio: AW88261', b'all six AW88261')):
        raise ValueError('wrong speaker implementation in '+MODULE)


def check_object(k):
    obj = k/MODULE/OBJECT
    entries = json.loads((obj.parent/'objects.json').read_bytes())
    amps = [path for path in entries if Path(path).name.lower().startswith('aw88')]
    if amps != ['/build/native-kexts/'+MODULE+'/'+OBJECT] or not obj.is_file() or obj.is_symlink():
        raise ValueError('unexpected amplifier object list')
    verify(obj.read_bytes())
    symbols = set(sp.check_output(['llvm-nm','-gUj',obj],text=True).split())
    expected = {f'__ZN5erhai{len(name)}{name}E{args}' for name, args in (
        ('ampsOn','Pv'), ('ampsOff','Pv'), ('ampsProbe','v'), ('tdmPins','b'))}
    if not expected <= symbols:
        raise ValueError('incomplete stereo or PCM interface')


def test():
    good = b'\0'.join(MARKERS)
    verify(good)
    for bad in [good.replace(value,b'') for value in MARKERS] + [
            good+MARKERS[0], good+b'Y700Amp: read ID port=', good+b'ErhaiAudio: AW88261']:
        try:
            verify(bad)
        except ValueError:
            continue
        raise AssertionError('accepted incorrect amplifier implementation')
    with tempfile.TemporaryDirectory() as tmp:
        w = Path(tmp)
        # Keep the actual guard, acquisition and restoration. Only substitute
        # the physical pins and transfer engine in the host translation unit.
        bus = (ROOT/'y700_av/bus.hpp').read_text()
        (w/'Bus.inc').write_text(bus[bus.index('struct Wire {'):bus.rindex('\n}')])
        code = once((ROOT/'y700_av/amps.cpp').read_text(), '#include "bus.hpp"', '')
        (w/'Stereo.inc').write_text(code)
        (w/'profile.inc').write_text('''static constexpr Reg profile[2][4]={
            {{3,0},{4,0xf240},{5,11},{6,4}}, {{3,0},{4,0xf240},{5,11},{6,5}}};
''')
        sp.run(['/usr/bin/clang++','-std=c++17','-O1','-Wall','-Wextra','-Werror',
                '-fsanitize=address,undefined','-fno-sanitize-recover=all',
                '-I',w,'-I',ROOT/'y700-macos/drivers/common/include',HERE/'test_stereo.cpp','-o',w/'stereo'],check=True)
        sp.run([w/'stereo'],check=True)


if __name__ == '__main__':
    test()
