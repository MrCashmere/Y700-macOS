# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Load the G7 extracted from the final BOOT.BIN, without opening the GPU."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

import native_metal as metal
from project import artifacts, extract, gate, identity, packed, unpack

def reject(directory):
    try:
        metal.check_pair(directory)
    except ValueError:
        return
    raise RuntimeError('invalid G7 pair was accepted')

def test():
    boot = artifacts/'combined/EFI/DARWIN/BOOT.BIN'
    _, _, rd, tc = gate.payload(boot)
    with tempfile.TemporaryDirectory(prefix='y700-g7-') as tmp:
        d = Path(tmp).resolve()
        img = d/'Project.img'
        img.write_bytes(unpack(packed.split(rd)[1]))
        extract(img, d/'Project')
        directory = d/'Project'/metal.extensions
        # 7zz represents extended attributes as named streams on the host.
        for name in metal.required:
            (directory/(name+':com.apple.provenance')).unlink(missing_ok=True)
        metal.check_pair(directory)
        if identity(directory/metal.plugin) not in gate.trusted(tc):
            raise RuntimeError('untrusted GPU plugin')
        # Only the harness and test vectors come from the offline distribution.
        # Use the installed executable and publication marker for the actual run.
        test_root = d/'G7'
        test_root.mkdir()
        for name, checksum in metal.manifest().items():
            source = directory if name in metal.required else metal.source
            path = test_root/name
            path.parent.mkdir(parents=True,exist_ok=True)
            shutil.copy(source/name,path)
            if metal.digest(path) != checksum:
                raise ValueError('wrong G7 test input '+name)
        shutil.copyfile(metal.source/'SHA256SUMS',test_root/'SHA256SUMS')
        subprocess.run([sys.executable,'-I','-B',test_root/'verify.py',test_root],
                       check=True,timeout=90)
        marker = test_root/metal.marker
        saved = marker.read_bytes()
        marker.unlink()
        reject(test_root)
        marker.write_bytes(b'0'*64+b'\n')
        reject(test_root)
        marker.write_bytes(saved)
        (test_root/metal.legacy.removeprefix(metal.extensions)).touch()
        reject(test_root)
        print('PASS BOOT.BIN G7 and rejection of missing/stale markers and mixed backends')

if __name__ == '__main__':
    test()
