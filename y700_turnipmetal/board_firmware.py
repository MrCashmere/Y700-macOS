# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Check the retained I GPU provider and the video firmware read from Project."""
import hashlib
import re
import shutil
import tomllib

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


def verify_display_segments(segments):
    def text(owner):
        try:
            return segments[owner, b'__TEXT'][1]
        except KeyError as exc:
            raise ValueError('missing display __TEXT for '+owner) from exc

    # Fileset keys are bundle suffixes. ErhaiBacklight is the build directory.
    verify_display(text('Sm8750Dpu'), text('NativeGopDisplay'), text('Backlight'))


def verify_display(dpu, gop, backlight):
    # A match elsewhere in the collection cannot identify the panel owner.
    for module in (dpu, gop, backlight):
        text = module.lower()
        if b'tianma nt36532' in text or b'ktz8866' in text:
            raise ValueError('unexpected display board')
    if b'Y700 UBWC VIG0/1:' not in dpu or b'Y700BL: AW99706A at 76' not in backlight:
        raise ValueError('missing Y700 panel or backlight driver')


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


VIDEO = 'Sm8750Video'
VPU = 'vpu35_4v.mbn'
MEMBER = VIDEO+'/'+VPU


def video_pin(board):
    video = tomllib.loads((board/'boards/erhai/board.toml').read_text())['video']
    files = tomllib.loads((board/'pins/vendor-firmware.lock.toml').read_text())['file']
    selected = [entry for entry in files if entry['path'] == MEMBER]
    if (video['firmware_path'] != MEMBER or video['firmware_name'] != 'qcom/sm8750/erhai/'+VPU
            or len(selected) != 1):
        raise ValueError('VPU board profile or firmware lock mismatch')
    pin, = selected
    if (pin['image'] != 'vendor.img' or pin['member'] != '/firmware/'+VPU
            or type(pin['size']) is not int or pin['size'] <= 0
            or not re.fullmatch('[0-9a-f]{64}', pin['sha256'])):
        raise ValueError('invalid VPU firmware pin')
    return pin['size'], bytes.fromhex(pin['sha256'])


def verify_video(parts, project, board):
    size, digest = video_pin(board)
    member = 'Library/Firmware/'+MEMBER
    if (VIDEO, b'__TEXT') not in parts:
        raise ValueError('missing VPU driver text')
    text = parts[VIDEO, b'__TEXT'][1]
    # Count complete markers, not call sites. The old spelling remains
    # in diagnostics and in a longer parameter.
    fields = text.split(b'\0')[:-1]
    paths = [p for p in fields if p.startswith(b'/') and p.endswith(b'/'+VPU.encode())]
    if paths != [('/'+member).encode()] or text.count(digest) != 1:
        raise ValueError('VPU driver path or firmware digest mismatch')
    if fields.count(b'yvv') != 2 or b'sm8750-video-vt' in fields:
        raise ValueError('VPU boot key marker mismatch')
    file = project/member
    # Check the actual names even on a case-insensitive extraction volume.
    copies = [p for p in project.rglob('*') if p.name.casefold() == VPU]
    if (copies != [file] or not file.is_file() or file.resolve() != file
            or file.stat().st_size != size or hashlib.sha256(file.read_bytes()).digest() != digest):
        raise ValueError('VPU firmware in Project does not match the board')
