#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""One private file-level update for the E baseline. No device writes."""
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED
from tempfile import TemporaryDirectory
from hashlib import sha256
import os, sys, subprocess
here=Path(__file__).resolve().parent
from project import artifacts as base
import native_metal as metal
import y700_release as release
out=base/'combined'
archive=base/f'Y700-Gen4-{release.SERIES}-v{release.VERSION}.zip'
os.umask(0o077)
if not __debug__:raise RuntimeError('assertions required')
subprocess.run([sys.executable,'-B',here/'verify.py'],check=True)
subprocess.run([sys.executable,'-B',here/'test_metal.py'],check=True)
subprocess.run(['bash',here/'test.sh',out/'EFI/DARWIN/erhai-sensors.pack'],check=True)
sources={'README.md':here/'PACKAGE.md','SHA256SUMS':out/'SHA256SUMS'}
license_text=(here.parent/'LICENSES/LicenseRef-MITNC-1.0.txt').read_bytes()
assert license_text.startswith(b'MIT + NO CLAUDE License (MITNC-1.0)\n')
readme=sources['README.md'].read_bytes()+b'\n## MITNC 1.0\n\n```text\n'+license_text+b'\n```\n'
readme+=b'\n## NativeMetal G7 and Mesa\n'+metal.notices()
assert 0<len(readme)<=65536, 'README exceeds the locked updater metadata limit'
for name in ('BOOT.BIN','erhai-sensors.pack'):
    sources['EFI/DARWIN/'+name]=out/'EFI/DARWIN'/name
with TemporaryDirectory(dir=base) as tmp:
    path=Path(tmp)/archive.name
    with ZipFile(path,'w',ZIP_DEFLATED,compresslevel=6) as z:
        for name,source in sources.items():
            z.writestr(name,readme if name=='README.md' else source.read_bytes())
    with ZipFile(path) as z:
        assert z.namelist()==list(sources) and z.testzip() is None
        assert z.read('README.md')==readme
        for name,source in sources.items():
            if name!='README.md':assert z.read(name)==source.read_bytes(),name
    digest=sha256(path.read_bytes()).hexdigest()
    path.replace(archive)
    archive.with_suffix('.zip.sha256').write_text(f'{digest}  {archive.name}\n')
    print('PASS archive',archive,digest)
