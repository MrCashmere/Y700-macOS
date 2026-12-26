# SPDX-License-Identifier: BSD-2-Clause-Patent
# Copyright (c) 2026 chenyuhao0628 and contributors.
"""Stage the patch 05 vendor list path in the TM03 copy of the I loader."""
import json
from pathlib import Path
import subprocess as sp
import sys
import tempfile
from display import HERE, ROOT, once

BOARD = ROOT/'y700-macos'
SOURCE, = (BOARD/'drivers/soc/sensors').glob('*/SensorsLoad.c')
MODULE = SOURCE.parent.name
FAT = BOARD/'drivers/common/fat'
ODM = '/odm/etc/sensor/config/json_list'
VENDOR = '/vendor/etc/sensors/config/json.lst'


def stage(out):
    out.mkdir()
    sp.run([sys.executable, '-B', SOURCE.parent.parent/'board-header.py',
            BOARD/'boards/erhai/board.toml', out/'ErhaiSensorsBoard.h'], check=True)
    s = SOURCE.read_text()
    start = 'uint32_t sl_contents(const SspPack *pack)'
    s = once(s, start, '''static int list_file(const SspPack *pack, const char *name)
{
    const int index = ssp_find(pack, name);
    if (index < 0) return 0;
    SspEntry entry;
    ssp_entry(pack, (uint32_t)index, &entry);
    return !(entry.flags & SSP_DIRECTORY);
}

''' + start)
    s = once(s, f'ssp_find(pack, "{ODM}") >= 0',
             f'list_file(pack, "{ODM}") || list_file(pack, "{VENDOR}")')
    loader = out/SOURCE.name
    loader.write_text(s)
    return [loader, '-I', out, '-I', SOURCE.parent, '-I', FAT]


def install(out, k):
    from energy import abi, out as output
    owner = k/MODULE/'SensorsLoad.o'
    assert owner.resolve() == owner and owner.stat().st_nlink == 1
    assert json.loads((owner.parent/'objects.json').read_bytes()).count(
        '/build/native-kexts/'+MODULE+'/'+owner.name) == 1
    obj, ref = out/owner.name, out/'Original.o'
    loader, *includes = stage(out)
    for src, dst in ((SOURCE, ref), (loader, obj)):
        sp.run(['/usr/bin/clang', '-std=c11', '-target', 'arm64e-apple-macosx26.0', '-mkernel',
                '-O2', '-ffreestanding', '-ffixed-x18', '-mno-red-zone', '-mgeneral-regs-only',
                '-fno-jump-tables', '-fno-builtin', '-Wall', '-Wextra', '-Werror',
                '-c', src, *includes, '-o', dst], check=True)
    def imports(file):
        return set(output('llvm-nm','-uj',file).split())
    assert abi(obj) == abi(ref) == abi(owner)
    assert imports(obj) == imports(ref)
    # Preserve the Apple compiler's stack checks and automatic initialization.
    assert imports(owner) <= imports(ref) <= imports(owner) | {'___stack_chk_fail','___stack_chk_guard','_bzero'}
    verify(obj.read_bytes())
    obj.replace(owner)
    print('PASS TM03 sensor loader, I exports and AUTH, matching local build imports')


def verify(text):
    for name in (ODM, VENDOR):
        if name.encode()+b'\0' not in text:
            raise ValueError('missing sensor JSON list path in '+MODULE)


def test():
    with tempfile.TemporaryDirectory() as tmp:
        out = Path(tmp).resolve()/'sensor-list'
        sp.run(['/usr/bin/clang', '-std=c11', '-Wall', '-Wextra', '-Werror', '-O1',
                '-fsanitize=address,undefined', '-fno-sanitize-recover=all', *stage(out),
                SOURCE.parent/'SensorsPack.c', FAT/'FatVolume.c', HERE/'test_sensor_list.c',
                '-o', out/'test'], check=True)
        sp.run([out/'test'], check=True)


if __name__ == '__main__':
    test()
