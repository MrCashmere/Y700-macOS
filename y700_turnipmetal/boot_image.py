# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Build a local TurnipMetal candidate from I and re-open the published bytes."""
from pathlib import Path
import os
import plistlib
import shutil
import struct
import sys
import tempfile

import boot_policy
import project
import project_owner
import verify
import y700_release as release
from project import gate, packed, run, sha

BASE_BOOT = '915d343fe1fb84841cf59318d70ea4401b4c5f749a89261b09a4466b5a593eee'
EFI = Path('EFI/DARWIN')
EXT = Path('System/Library/Extensions')
OLD = EXT/'NativeAdrenoMetal.bundle'
NEW = EXT/'TurnipMetal.bundle'
PROBE = Path('opt/erhai/libexec/erhai-metal-probe')
CHANGES = (
    ('MacOS/NativeAdrenoMetal', 'MacOS/TurnipMetal'),
    ('MacOS/libvulkan_freedreno.dylib', 'Resources/libAdrenoCompiler.dylib'),
    ('Resources/gpu-build.json', 'Resources/compiler.identity'),
    ('Info.plist', 'Info.plist'),
    ('_CodeSignature/CodeResources', '_CodeSignature/CodeResources'),
)


def modules(kc):
    key = b'<key>_PrelinkInfoDictionary</key>'
    assert kc.count(key) == 1
    pos = kc.index(key)
    records = plistlib.loads(kc[kc.rindex(b'<plist', 0, pos):kc.index(b'</plist>', pos)+8])
    return sorted((r['CFBundleIdentifier'], bool(r.get('_PrelinkExecutableLoadAddr')))
                  for r in records['_PrelinkInfoDictionary'])


def baseline(base, expected_boot=BASE_BOOT):
    source = base/'combined'
    boot = source/EFI/'BOOT.BIN'
    data = boot.read_bytes()
    assert sha(data) == expected_boot
    kc, tree, rd, tc = gate.payload(boot)
    assert packed.split(rd)[1] == (source/'project.packed').read_bytes()
    assert tc == (source/'project.trustcache').read_bytes()
    assert (source/EFI/'erhai-sensors.pack').read_bytes() == (base/'private/erhai-sensors.pack').read_bytes()
    return data[16:1040], tree, rd, tc, modules(kc)


def command_line(head, tree):
    key = b'erhai-boot-args'.ljust(32, b'\0')
    assert tree.count(key) == 1
    pos = tree.index(key)+32
    size, = struct.unpack_from('<I', tree, pos)
    tail = tree[pos+4:pos+4+size]
    assert size and len(tail) == size and tail[-1:] == b'\0'
    return head.rstrip(b'\0').decode()+' '+tail[:-1].decode()


def graphics_head(head):
    """Only the GPU was replaced wholesale. The I display drivers still use aliases."""
    tokens = head.rstrip(b'\0').split()
    retired = {b'ygu=1', b'sm8750-gpu-mem=paged', b'sm8750-gpu-idle=2',
               b'ygd=8', b'sm8750-gpu-cohtest=1'}
    reserve = b'ygw=1536'
    assert all(tokens.count(t) == 1 for t in retired | {reserve})
    result = b' '.join(b'sm8750-gpu-mem-ws-reserve-mib=1536' if t == reserve else t
                       for t in tokens if t not in retired)
    if os.environ.get('Y700_TM03'):
        result += b' native-gop-display-shot=1'
    assert len(result) < len(head) == 1024
    return result.ljust(1024, b'\0')


def identity(path):
    run('codesign', '--verify', '--strict', path)
    return project.identity(path)


def graphics_trust(tmp, tc, root):
    # Use I's normal Project inventory builder and the original system layers.
    layers = gate.modules(tc)
    assert len(layers) == 4
    system = struct.pack('<4I', 3, 16, 16+len(layers[1]), 16+len(layers[1])+len(layers[2])) + b''.join(layers[1:])
    own = gate.trusted(tc)-gate.trusted(system)
    assert project.records(system, own) == tc
    before = tmp/'original.bundle/Contents'
    after = root/NEW/'Contents'
    old = {identity(before/a) for a, _ in CHANGES[:2]} | {identity(tmp/'original-probe')}
    new = {identity(after/b) for _, b in CHANGES[:2]} | {identity(root/PROBE)}
    assert len(old) == len(new) == 3 and old <= own
    if (tmp/'original-status.app').is_dir():
        from y700_powerkit.integration import APP, STATUS
        old.add(identity(tmp/'original-status.app'/STATUS.relative_to(APP)))
        new.add(identity(root/STATUS))
        assert len(old) == len(new) == 4 and old <= own
    result = project.records(system, (own-old) | new)
    assert gate.modules(result)[1:] == layers[1:]
    assert gate.trusted(result) == (gate.trusted(tc)-old) | new
    return result


def write_project(tmp, out, tc):
    root = tmp/'desktop'
    img = tmp/'project.img'
    mount = tmp/'mount'
    mount.mkdir()
    assert img.resolve() == img and img.is_file() and img.stat().st_nlink == 1
    assert project.inventory(root/NEW/'Contents').keys() == {b for _, b in CHANGES}
    trust = graphics_trust(tmp, tc, root)
    # Only attach the disposable regular file created by lab.desktop. Reusing
    # the six existing inodes preserves root ownership and directory metadata.
    run('/usr/bin/hdiutil', 'attach', '-imagekey', 'diskimage-class=CRawDiskImage',
        '-owners', 'off', '-nobrowse', '-noautoopen', '-mountpoint', mount, img)
    try:
        assert os.path.ismount(mount) and not mount.is_symlink()
        assert (mount/OLD).resolve() == mount/OLD and not (mount/NEW).exists()
        (mount/OLD).rename(mount/NEW)
        contents = mount/NEW/'Contents'
        for old, new in CHANGES:
            src, dst = contents/old, contents/new
            assert src.resolve() == src and dst.resolve() == dst
            assert src.read_bytes() == (tmp/'original.bundle/Contents'/old).read_bytes()
            if src != dst:
                assert not dst.exists()
                src.rename(dst)
            dst.write_bytes((root/NEW/'Contents'/new).read_bytes())
            dst.chmod(0o755 if new in ('MacOS/TurnipMetal', 'Resources/libAdrenoCompiler.dylib') else 0o644)
        assert (mount/PROBE).resolve() == mount/PROBE
        assert (mount/PROBE).read_bytes() == (tmp/'original-probe').read_bytes()
        (mount/PROBE).write_bytes((root/PROBE).read_bytes())
        if (tmp/'original-status.app').is_dir():
            from y700_powerkit.integration import write_menu
            write_menu(tmp, mount)
        run('codesign', '--verify', '--deep', '--strict', '--verbose=3', mount/NEW)
    finally:
        run('/usr/bin/hdiutil', 'detach', mount)
    run('/sbin/fsck_apfs', '-n', img)
    packed.pack(img, out/'project.packed')
    assert project.unpack((out/'project.packed').read_bytes()) == img.read_bytes()
    (out/'project.trustcache').write_bytes(trust)
    print('PASS Project APFS roundtrip, signed graphics inventory and unchanged system layers')


def check_project(tmp, payload, tc, base_tc, scratch=None):
    scratch = scratch or tmp
    img = scratch/'readback.img'
    img.write_bytes(project.unpack(payload))
    project_owner.verify(img)
    meta = project_owner.listing(img)
    root = scratch/'readback'
    actual = project.extract(img, root)
    expected = project.inventory(tmp/'desktop')
    changed = [NEW/'Contents'/name for _, name in CHANGES]+[PROBE]
    if (tmp/'original-status.app').is_dir():
        from y700_powerkit.integration import STATUS, check_app, strip_streams
        strip_streams(root, meta, scratch/'status-readback-streams')
        actual = project.inventory(root)
        check_app(root)
        changed.append(STATUS)
    for index, file in enumerate(changed):
        entry = meta[str(file)]
        assert entry['User ID'] == entry['Group ID'] == '0' and entry['Links'] == '1', file
        executable = file == PROBE or file.name in ('TurnipMetal', 'libAdrenoCompiler.dylib', 'ErhaiStatus')
        assert entry['Mode'] == ('-rwxr-xr-x' if executable else '-rw-r--r--'), file
        stream = str(file)+':com.apple.provenance'
        if stream in actual and stream not in expected:
            # 7zz extracts macOS provenance xattrs as colon-suffixed siblings.
            # Never accept a real file in the volume under that name.
            assert stream not in meta
            (root/stream).rename(scratch/('provenance-'+str(index)))
            del actual[stream]
    assert actual == expected, [f for f in actual.keys() | expected.keys() if actual.get(f) != expected.get(f)]
    assert not (root/OLD).exists() and (root/NEW).is_dir()
    run('codesign', '--verify', '--deep', '--strict', '--verbose=3', root/NEW)
    assert tc == graphics_trust(tmp, base_tc, root)
    trusted = gate.trusted(tc)
    count = 0
    for name in actual:
        path = root/name
        with path.open('rb') as f:
            if f.read(4) != bytes.fromhex('cffaedfe'):
                continue
        assert project.identity(path) in trusted, name
        count += 1
    assert count >= 5
    print('PASS APFS readback', len(actual), 'files,', count, 'Mach-O identities, modes and signatures')
    return root


def readback(tmp, base, path, personality, check_kernel, expected=None, *, expected_boot=BASE_BOOT, powerkit=None):
    if powerkit == 'all':
        from y700_powerkit import integration
        for name in integration.PROFILES:
            readback(tmp, base, path/name, personality, check_kernel, expected, expected_boot=expected_boot, powerkit=name)
        integration.check_set(tmp, path)
        return
    head, tree, rd, tc, original_modules = baseline(base, expected_boot)
    head = graphics_head(head)
    if powerkit:
        from y700_powerkit import integration
        tree = integration.boot_tree(head, tree, powerkit)
    boot = path/EFI/'BOOT.BIN'
    sensor = path/EFI/'erhai-sensors.pack'
    for file in (boot, sensor, path/'SHA256SUMS', path/'boot-args.txt'):
        assert file.is_file() and file.resolve() == file, file
    data = boot.read_bytes()
    pack = sensor.read_bytes()
    assert pack == (base/'combined'/EFI/sensor.name).read_bytes()
    digest = sha(data)
    assert (path/'SHA256SUMS').read_text() == (
        f'{digest}  EFI/DARWIN/BOOT.BIN\n{sha(pack)}  EFI/DARWIN/erhai-sensors.pack\n')
    assert len(data) == 1040+sum(struct.unpack_from('<4I', data))
    kc, dt, ramdisk, trust = gate.payload(boot)
    # The reader reopens the file. Bind all four parts to the exact bytes
    # whose profile digest can authorize a historical readback.
    at = 1040
    for size, part in zip(struct.unpack_from('<4I', data), (kc, dt, ramdisk, trust), strict=True):
        if memoryview(data)[at:at+size] != part:
            raise ValueError('BOOT changed while reading its payload')
        at += size
    archive = (powerkit or 'base', digest) if expected is None else None
    assert all((kc, dt, ramdisk, trust)) and dt == tree and data[16:1040] == head
    if expected is not None:
        assert kc == expected
    assert modules(kc) == original_modules, 'I module list or executable presence changed'
    print('PASS', len(original_modules), 'I bundle IDs and executable presence preserved')
    command = command_line(head, dt)
    boot_policy.validate(command, tm03=bool(os.environ.get('Y700_TM03')), profile=powerkit)
    assert (path/'boot-args.txt').read_text() == command+'\n'
    flags = command.encode().split()
    keys = [f.partition(b'=')[0] for f in flags]
    assert len(keys) == len(set(keys))
    assert (b'native-gop-display-shot=1' in flags) == bool(os.environ.get('Y700_TM03'))
    assert b'sm8750-gpu-mem-ws-reserve-mib=1536' in flags
    assert b'\0sm8750-gpu-mem-ws-reserve-mib\0' in kc
    for old in (b'ygw', b'ygu', b'sm8750-gpu-mem', b'sm8750-gpu-idle', b'ygd', b'sm8750-gpu-cohtest'):
        assert old not in keys and b'\0'+old+b'\0' not in kc, old
    assert all(f in flags for f in (b'ys=1', b'yvv=1', b'sm8750-usb-hid=1'))
    print('PASS v0.15 GPU render reserve 1536 MiB, I display, video and USB options')
    for flag in b'yg=1 yf=4 yl=1 sm8750-gpu=2 sm8750-dpu=2 sm8750-rotate=3 project-image=1 sm8750-sleep=1 sm8750-gpu-suspend=1'.split():
        assert flags.count(flag) == 1, flag
    assert not any(flag.startswith(b'ydu=') for flag in flags)
    seed, payload = packed.split(ramdisk)
    assert seed == packed.split(rd)[0]
    scratch = tmp/('readback-'+powerkit) if powerkit else tmp
    if powerkit:
        scratch.mkdir()
    root = check_project(tmp, payload, trust, tc, scratch)
    if powerkit:
        old = gate.payload(base/'combined'/EFI/'BOOT.BIN')[0]
        check_kernel(release, kc, root, personality, touch_dma_base=old, archive=archive)
        integration.verify(kc)
    else:
        check_kernel(release, kc, root, personality, archive=archive)
    verify.verify_usb(kc, flags)
    for tag in (b'org.erhai.driver.Sm8750Camera', b'org.erhai.driver.Sm8750Dp\0', b'Y700DPAudio',
                b'DPU DSC8 FEC', b'2ppc/LM4+5', b'Y700Native: mirror=', b'Y700Native: keyboard-route=',
                b'Y700 Hall: subscribe', b'Y700 AW86937', b'Y700 FSA4480', b'USB-C Headphones',
                b'Y700Sdhc: resume', b'Y700 supply: input=', b'Y700 PAN: port=', b'Y700Power: short press',
                b'ADC1/ADC2 and DEC0/DEC1 active', b'Sm8750Torch', b'Sm8750Sensors', b'y700_touch_path'):
        assert tag in kc, tag
    if powerkit:
        # The I report() instruction offsets no longer exist in the source-built touch driver.
        integration.verify_ota(tmp, boot, sha(data))
    else:
        run(sys.executable, '-B', project.here.parent/'analysis_y700/verify_touch.py', boot)
    print('PASS BOOT.BIN', len(data), 'bytes.', powerkit or 'I', 'device tree, Data seed, sensors, DP and peripherals')


def create(tmp, base, build, kernel, destination, personality, check_kernel, *, expected_boot=BASE_BOOT, powerkit=None):
    head, tree, rd, tc, _ = baseline(base, expected_boot)
    head = graphics_head(head)
    if powerkit:
        from y700_powerkit import integration
    out = tmp/'combined'
    write_project(tmp, out, tc)
    # All policies use the very same KC, sensors, Project image, trust cache and Data seed.
    destination.parent.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(dir=destination.parent, prefix='.turnip-') as stage:
        path = Path(stage)/'candidate'
        profiles = integration.PROFILES if powerkit == 'all' else (powerkit,)
        for name in profiles:
            target = path/name if powerkit == 'all' else path
            dt = integration.boot_tree(head, tree, name) if name else tree
            command = command_line(head, dt)
            boot_policy.validate(command, tm03=bool(os.environ.get('Y700_TM03')), profile=name)
            build.publish(out, 'TurnipMetal', kernel, dt, rd, tc, head, command)
            shutil.copytree(out/EFI, target/EFI)
            for file in ('SHA256SUMS', 'boot-args.txt'):
                shutil.copyfile(out/file, target/file)
            readback(tmp, base, target, personality, check_kernel, expected=kernel,
                     expected_boot=expected_boot, powerkit=name)
        if powerkit == 'all':
            integration.finish_set(tmp, path)
        if destination.exists() or destination.is_symlink():
            raise FileExistsError(destination)
        path.rename(destination)
    print('PASS verified local candidate', destination)
