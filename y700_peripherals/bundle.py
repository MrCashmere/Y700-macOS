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
out=base/'combined'
archive=base/'Y700-Gen4-E-Combined-R3.zip'
os.umask(0o077)
if not __debug__:raise RuntimeError('assertions required')
subprocess.run([sys.executable,'-B',here/'verify.py'],check=True)
subprocess.run(['bash',here/'test.sh',out/'EFI/DARWIN/erhai-sensors.pack'],check=True)
sources={'README.md':here/'PACKAGE.md','SHA256SUMS':out/'SHA256SUMS'}
for name in ('BOOT.BIN','erhai-sensors.pack'):
    sources['EFI/DARWIN/'+name]=out/'EFI/DARWIN'/name
with TemporaryDirectory(dir=base) as tmp:
    path=Path(tmp)/archive.name
    with ZipFile(path,'w',ZIP_DEFLATED,compresslevel=6) as z:
        for name,source in sources.items():
            z.writestr(name,source.read_bytes())
    with ZipFile(path) as z:
        assert z.namelist()==list(sources) and z.testzip() is None
        for name,source in sources.items():assert z.read(name)==source.read_bytes(),name
    digest=sha256(path.read_bytes()).hexdigest()
    path.replace(archive)
    archive.with_suffix('.zip.sha256').write_text(f'{digest}  {archive.name}\n')
    print('PASS archive',archive,digest)
