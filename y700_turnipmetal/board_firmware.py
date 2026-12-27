# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Check the retained I GPU provider and the touch and video firmware read from Project."""
import hashlib
from pathlib import Path
import re
import struct
import sys
import tomllib

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT))
from y700_ci import elden
from y700_touch_dma import candidate as touch

BOARD = ROOT/'y700-macos'
GPU = 'Sm8750Gpu'
ADRENO = 'Adreno830'
VIDEO = 'Sm8750Video'
VPU = 'vpu35_4v.mbn'
MEMBER = VIDEO+'/'+VPU
TOUCH = 'novatek/nt36536-xn242.bin'

# The single I profile. elden 7852d821, config/elden_config.toml [device]
# and [firmware] agree with the four active rows of our StockFirmware.h.
# The I video path and image are retained from 59de804, independently of
# the different elden video experiment. Do not select alternate stock rows.
FC_16_512_BOARD = '3e3ee2a2a5b9c2da1a2a2a29079dce432c293ef1902e27b7a6ee147af4dbada5'
I_VIDEO = (2417352, bytes.fromhex('4fbe0a9709449bbb714a20acad9503b5e4e8feff51e0b76988370d1e753f9c65'))

ZAP = 'gen80000_zap.mbn'
GPU_PINS = {
    'gen80000_gmu.bin': (88896, bytes.fromhex('1ad8175e6cd01ea76c64d20b83600038c52dd29844b48d57b11b769b038863a5')),
    'gen80000_sqe.fw': (111892, bytes.fromhex('9c8f009bea112d7c06dd2ccb67e889999459e53b92f0f4859f5ea0db067ad6b5')),
    'gen80000_aqe.fw': (25340, bytes.fromhex('f04cb97e1e629b9003a26c5670b8f7e5b7bfeca95d35b2abd581fd8672efed20')),
    ZAP: (12088, bytes.fromhex('fe464b2249e03fbe9a60e14e5cc7f3747cabcec34d166bda22972678c7c2db47')),
}
VARIANTS = ('VendorFirmware.o', 'coalesced/VendorFirmware.o')


def check_profile():
    # Local metadata only. E, I and historical readback need no elden checkout.
    if elden.manifest()['elden_inputs'].get(elden.BOARD) != FC_16_512_BOARD:
        raise ValueError('unknown TB322FC firmware profile')


def direct(file):
    if file.resolve() != file or not file.is_file() or file.stat().st_nlink != 1:
        raise ValueError('missing or indirect board input: '+str(file))
    return file


def check_image(name, data, pin):
    size, digest = pin
    if len(data) != size or hashlib.sha256(data).digest() != digest:
        raise ValueError('firmware length or digest mismatch: '+name)


def check_file(file, pin):
    if direct(file).stat().st_size != pin[0]:
        raise ValueError('firmware size mismatch: '+file.name)
    check_image(file.name, file.read_bytes(), pin)


def inventory(project):
    check_profile()
    root = project/'Library/Firmware'
    expected = {root/ADRENO/name: pin for name, pin in GPU_PINS.items()}
    expected[root/TOUCH] = touch_pin()
    names = {file.name for file in expected}
    copies = {p for p in project.rglob('*') if p.name.casefold() in names}
    if copies != expected.keys():
        raise ValueError('missing, duplicate or aliased GPU or touch firmware')
    for file, pin in expected.items():
        check_file(file, pin)
    return {name: pin[1] for name, pin in GPU_PINS.items()}


def vendor_pin(board, member):
    lock = direct(board/'pins/vendor-firmware.lock.toml')
    files = tomllib.loads(lock.read_text()).get('file')
    if not isinstance(files, list):
        raise ValueError('invalid firmware lock')
    name = Path(member).name
    # The retained lock still names the original DTBO property. The FC digest is checked separately.
    if member == TOUCH:
        image, source = 'dtbo.img', 'nt36536@0/firmware-data-0'
    else:
        image, source = 'vendor.img', '/firmware/'+name
    names = {name, Path(source).name}
    # Count aliases on both sides of extraction, including a second
    # installation path for the same vendor member.
    selected = []
    for entry in files:
        if not isinstance(entry, dict) or not all(isinstance(entry.get(k), str) for k in ('path', 'member')):
            raise ValueError('invalid firmware lock entry')
        if any(Path(entry[k]).name.casefold() in names for k in ('path', 'member')):
            selected.append(entry)
    if len(selected) != 1:
        raise ValueError('missing or ambiguous firmware lock: '+member)
    pin, = selected
    if (pin.keys() - {'license'} != {'path', 'image', 'member', 'size', 'sha256'}
            or pin['path'] != member or pin['image'] != image or pin['member'] != source
            or sum(str(row.get('sha256')).lower() == pin['sha256'] for row in files) != 1
            or type(pin['size']) is not int or pin['size'] <= 0
            or not isinstance(pin['sha256'], str) or not re.fullmatch('[0-9a-f]{64}', pin['sha256'])):
        raise ValueError('invalid firmware pin: '+member)
    return pin['size'], bytes.fromhex(pin['sha256'])


def touch_pin():
    # patch_y700_touch.py recomputes the digest after padding the raw file to 258048 bytes.
    # Check the padded Project member against the independent NT36536 driver digest first.
    pin = vendor_pin(BOARD, TOUCH)
    if pin != (258048, touch.FIRMWARE):
        raise ValueError('touch firmware lock disagrees with the I driver')
    return pin


def validate(provider, release, files):
    # The release archive and the I kernel were independently pinned by lab.py.
    # A change anywhere outside the one board-specific record needs ABI review.
    if files != {name: pin[1] for name, pin in GPU_PINS.items()} or len(provider) != len(release):
        raise ValueError('incomplete firmware inventory or unexpected provider size')
    for name, digest in files.items():
        if provider.count(digest) != 1 or (name != ZAP and release.count(digest) != 1):
            raise ValueError('GPU firmware provider mismatch: '+name)
    pos = provider.index(files[ZAP])
    end = pos+len(files[ZAP])
    # The vendor lock describes the unmodified release ZAP, never the I image.
    original = vendor_pin(BOARD, ADRENO+'/'+ZAP)
    if ((GPU_PINS[ZAP][0], release[pos:end]) != original
            or release.count(original[1]) != 1 or original[1] in provider):
        raise ValueError('unexpected release ZAP record')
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
    video_file(project, BOARD)
    for folder in (board, target):
        found = {p.relative_to(folder).as_posix() for p in folder.rglob('*')
                 if p.name.casefold() == VARIANTS[0].casefold()}
        if found != set(VARIANTS):
            raise ValueError('missing, duplicate or aliased GPU provider')
    providers = {}
    for name in VARIANTS:
        data = direct(board/name).read_bytes()
        validate(data, direct(target/name).read_bytes(), files)
        providers[name] = data
    for name, data in providers.items():
        (target/name).write_bytes(data)
        if direct(target/name).read_bytes() != data:
            raise ValueError('board firmware provider copy')
    print('PASS exact I firmware providers, four GPU images, v0.15 ABI')


def verify(kc, project, parts):
    # kc_native.py places read-only constants in __TEXT or __DATA_CONST.
    owner = [data for (module, section), (_, data) in parts.items()
             if module == GPU and section in (b'__TEXT', b'__DATA_CONST')]
    _, release_zap = vendor_pin(BOARD, ADRENO+'/'+ZAP)
    if release_zap in kc:
        raise ValueError('release ZAP in linked I collection')
    # NativeAdrenoFirmware.h stores uint64 length, digest and header_bytes
    # (56-byte records). VendorFirmware.cpp uses the board's FirmwareFile
    # with uint32 length (48-byte records). Only the latter owns the FC ZAP.
    # The first three pins must occur in both tables, never in a sibling.
    files = inventory(project)
    provider = [struct.pack('<I', GPU_PINS[name][0]) + digest for name, digest in files.items()]
    common = [struct.pack('<Q', size) + digest + struct.pack('<I', header)
              for (size, digest), header in zip(list(GPU_PINS.values())[:3], (0, 4, 4), strict=True)]
    for rows, stride in ((provider, 48), (common, 56)):
        locations = [(data, data.index(rows[0])) for data in owner if rows[0] in data]
        if len(locations) != 1:
            raise ValueError('missing or ambiguous GPU firmware table')
        data, start = locations[0]
        if not all(data.startswith(row, start + i*stride) for i, row in enumerate(rows)):
            raise ValueError('unexpected GPU firmware record layout')
    for name, digest in files.items():
        copies = 1 if name == ZAP else 2
        if kc.count(digest) != copies or sum(data.count(digest) for data in owner) != copies:
            raise ValueError('missing, duplicate or misplaced GPU firmware digest: '+name)
    verify_video(parts, project, BOARD)
    print('PASS four Project firmware digests in linked GPU collection')
    print('PASS I VPU driver and Project path, length, SHA-256 and two yvv markers in video __TEXT')


def video_pin(board):
    check_profile()
    video = tomllib.loads(direct(board/'boards/erhai/board.toml').read_text()).get('video', {})
    pin = vendor_pin(board, MEMBER)
    if (not isinstance(video, dict) or video.keys() - {'firmware_path', 'firmware_name', 'carveout_base', 'carveout_size'}
            or video.get('firmware_path') != MEMBER or video.get('firmware_name') != 'qcom/sm8750/erhai/'+VPU
            or pin != I_VIDEO):
        raise ValueError('VPU board profile or firmware lock mismatch')
    return pin


def video_file(project, board):
    pin = video_pin(board)
    file = project/'Library/Firmware'/MEMBER
    if [p for p in project.rglob('*') if p.name.casefold() == VPU] != [file]:
        raise ValueError('missing, duplicate or aliased VPU firmware')
    check_file(file, pin)
    return file


def verify_video(parts, project, board):
    video_file(project, board)
    _, digest = I_VIDEO
    member = 'Library/Firmware/'+MEMBER
    if (VIDEO, b'__TEXT') not in parts:
        raise ValueError('missing VPU driver text')
    text = parts[VIDEO, b'__TEXT'][1]
    # Count complete markers, not call sites. The old spelling remains
    # in diagnostics and in a longer parameter.
    fields = text.split(b'\0')[:-1]
    paths = [p for p in fields if p.lower().endswith(b'/'+VPU.encode())]
    if (paths != [('/'+member).encode()] or text.count(digest) != 1
            or sum(data.count(digest) for _, data in parts.values()) != 1):
        raise ValueError('VPU driver path or firmware digest mismatch')
    if fields.count(b'yvv') != 2 or b'sm8750-video-vt' in fields:
        raise ValueError('VPU boot key marker mismatch')
