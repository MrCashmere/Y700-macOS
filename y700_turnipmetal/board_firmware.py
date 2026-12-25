# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Keep the verified I firmware provider and check its exact v0.15 interface."""
import hashlib
import shutil

ZAP = 'gen80000_zap.mbn'
LENGTHS = {'gen80000_gmu.bin': 88896, 'gen80000_aqe.fw': 25340,
           'gen80000_sqe.fw': 111892, ZAP: 12088}
VARIANTS = ('VendorFirmware.o', 'coalesced/VendorFirmware.o')


def inventory(project):
    folder = project/'Library/Firmware/Adreno830'
    result = {}
    for name, size in LENGTHS.items():
        file = folder/name
        if not file.is_file() or file.is_symlink() or file.stat().st_size != size:
            raise ValueError('invalid Adreno firmware: '+name)
        result[name] = hashlib.sha256(file.read_bytes()).digest()
    return result


def validate(provider, release, files):
    # The release archive and the I kernel were independently pinned by lab.py.
    # A change anywhere outside the one board-specific record needs ABI review.
    if set(files) != set(LENGTHS) or len(provider) != len(release):
        raise ValueError('incomplete firmware inventory or unexpected provider size')
    for name, digest in files.items():
        if provider.count(digest) != 1 or (name != ZAP and release.count(digest) != 1):
            raise ValueError('GPU firmware provider mismatch: '+name)
    pos = provider.index(files[ZAP])
    end = pos+len(files[ZAP])
    if release[:pos] != provider[:pos] or release[end:] != provider[end:]:
        raise ValueError('unexpected VendorFirmware ABI or code change')


def install(board, target, project):
    files = inventory(project)
    for name in VARIANTS:
        validate((board/name).read_bytes(), (target/name).read_bytes(), files)
    for name in VARIANTS:
        shutil.copyfile(board/name, target/name)
        if (board/name).read_bytes() != (target/name).read_bytes():
            raise ValueError('board firmware provider copy')
    print('PASS exact I firmware providers, four GPU images, v0.15 ABI')


def verify(kc, project):
    for name, digest in inventory(project).items():
        if digest not in kc:
            raise ValueError('missing board firmware digest in kernel: '+name)
    print('PASS four Project firmware digests in linked GPU collection')
