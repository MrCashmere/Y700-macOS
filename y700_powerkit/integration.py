# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Add opt-in TB322FC sleep, charge and local OTA to the TurnipMetal candidate."""
from pathlib import Path
import os
import subprocess as sp
import sys
import struct
import shutil
import plistlib
import tempfile
from . import cold

ROOT = Path(__file__).resolve().parents[1]
PROFILES = ('safe', 'charge', 'panel', 'full')


def test():
    with tempfile.TemporaryDirectory() as td:
        out = Path(td)/'cold'
        cold.test(out)
        cold.compile_slice(out)
        sp.run(['/usr/bin/clang', '-fobjc-arc', '-Wall', '-Wextra', '-Werror', '-framework', 'Foundation',
                ROOT/'y700_powerkit/test_menu.m', '-o', out/'menu-test'], check=True)
        sp.run([out/'menu-test'], check=True)
        from . import test_usb_locale
        test_usb_locale.check(out/'menu-test')
    for cmd in (['y700_ufs/write_booster.py', '--kernel'],
                ['y700_touch_dma/candidate.py', '--kernel'],
                ['y700_esp/build.py', '--kernel'], ['y700_dual/test_reconnect.py'],
                ['y700_charge/test.py', '--kernel']):
        sp.run([sys.executable, '-B', *cmd], cwd=ROOT, check=True)
    for cmd in (['y700_ota/test.sh'], ['y700_dual/test_pan.sh'], ['y700_dp/test.sh', '--dock-sleep'], ['y700_dual/test_power_telemetry.sh', '--estimates']):
        sp.run(['bash', *cmd], cwd=ROOT, check=True)


def install(w, k, desktop):
    import dock_sleep
    import power_telemetry
    from y700_ufs import write_booster
    from y700_touch_dma import candidate as touch
    from y700_charge import build as charge
    from y700_esp import build as esp
    assert w.resolve() == w and k.resolve() == w/'native-kexts' and w != ROOT.parent/'work'
    write_booster.install(w)
    touch.install(w, k)
    dock_sleep.install(w, k)
    power_telemetry.install(w, k)
    charge.install(w, k)
    esp.install(w, k)
    cold.install(w, k)


def verify(kc):
    from y700_touch_dma import candidate as touch
    from y700_charge import build as charge
    from y700_esp import build as esp
    touch.check_image(kc)
    charge.verify(kc)
    esp.verify(kc)
    for marker in (b'Y700SleepState', b'Y700ColdPanelReady', b'Y700ColdPanelDepth', b'Y700ColdRebuilds', b'Y700ColdCancelled',
                   b'Y700ColdFailed', b'Y700ScanoutBlocked', b'undo-unconfirmed', b'Y700ColdCancelRefused',
                   b'MDSS power lost during capture', b'elden-clear-input-generation', b'EldenFirmwareProbeComplete',
                   b'DSI video restore unconfirmed', b'Y700 DPU: interrupt restore unconfirmed',
                   b'Y700 panel not quiescent', b'sm8750-sleep-cancel',
                   b'Y700HostSleepGuard', b'Y700DPSleepGuard', b'Y700 DP: docked power key',
                   b'Y700EstimatedInputMw', b'Y700FirmwareManagedPower', b'UfsWbResumeChecks'):
        assert marker in kc, marker
    if os.environ.get('Y700_TM03'):
        assert b'Y700 DPU: wake bandwidth unconfirmed after MMCX restore' in kc
        assert b'scanout-counter-regressed' in kc
        assert b'idle-scanout-unconfirmed' in kc
    print('PASS PowerKit 05 kernel features')


def boot_tree(head, tree, profile):
    """The first 896 bytes and every non-argument ADT property remain unchanged."""
    if profile not in PROFILES:
        raise ValueError(profile)
    key = b'erhai-boot-args'.ljust(32, b'\0')
    assert tree.count(key) == 1 and len(head.rstrip(b'\0')) < 896
    pos = tree.index(key) + len(key)
    size, = struct.unpack_from('<I', tree, pos)
    end = pos + 4 + ((size+3) & ~3)
    raw = tree[pos+4:pos+4+size]
    assert raw.endswith(b'\0') and not any(tree[pos+4+size:end])
    tail = raw[:-1].decode('ascii').split()
    assert tail.count('sm8750-sleep-state=2') == 1
    if profile == 'full':
        tail[tail.index('sm8750-sleep-state=2')] = 'sm8750-sleep-state=3'
        tail.append('sm8750-gpu-suspend-rails=0')
    tail += ['sm8750-sleep-wake=1', 'sm8750-sleep-poll=250', 'sm8750-sleep-cancel=1',
             'native-ufs-suspend-cancel=1',
             'sm8750-dpu-cold=' + ('3' if profile in ('panel','full') else '0'),
             'elden-touch-dma=' + str(int(profile in ('panel','full'))),
             'elden-charge-ctrl=' + str(int(profile in ('charge','full')))]
    merged = head.rstrip(b'\0').decode('ascii').split() + tail
    assert len(merged) == len({token.split('=')[0] for token in merged})
    assert len(' '.join(merged)) < 4096
    value = ' '.join(tail).encode('ascii')+b'\0'
    return tree[:pos]+struct.pack('<I', len(value))+value+bytes(-len(value)%4)+tree[end:]


APP = Path('opt/erhai/Applications/ErhaiStatus.app')
STATUS = APP/'Contents/MacOS/ErhaiStatus'
# Signed executable shared by the four archived TM03 PowerKit 05 profiles.
A16_MENU = '11f9959e05ef5e4d258fcdc1acec6bf848ab63a92f958294f53c8c077807e1c0'
ARCHIVED_OTA = '2dbc7a335e36feef98790a4ba4a153e1c25fb8cfdc793dc0fe150136beca1bf2'
ARCHIVED_MENU = '3e79e8fb675560c20bb4736099cf8128765342eee01822b1a100a1dc5c241556'


def expected_menu(inventory, archive):
    # Keep the complete local resource inventory. Only a standalone readback
    # with a matching whole BOOT and policy may select the historical binary.
    if str(STATUS) not in inventory:
        raise ValueError('missing staged PowerKit status executable')
    if os.environ.get('Y700_TM03') and archive and archive[0] in PROFILES:
        import thermal
        import previous_release
        if thermal.historical(archive):
            return {**inventory, str(STATUS): ARCHIVED_MENU}
        if previous_release.matches(archive):
            return {**inventory, str(STATUS): A16_MENU}
    return inventory


def strip_streams(root, meta, dest):
    # 7zz exposes extended attributes as adjacent files, invalidating the app signature.
    for stream in (root/APP).rglob('*:com.apple.provenance'):
        rel = stream.relative_to(root)
        assert stream.resolve() == stream and stream.stat().st_nlink == 1 and stream.is_file()
        assert str(rel) not in meta and str(rel).split(':')[0] in meta
        saved = dest/rel
        saved.parent.mkdir(exist_ok=True, parents=True)
        stream.rename(saved)


def check_app(root):
    sp.run(['codesign', '--verify', '--deep', '--strict', root/APP], check=True)
    binary = (root/STATUS).read_bytes()
    for key in (b'elden-charge-mode', b'elden-clear-fw-charge-ctrl', b'EldenFwCtrlClearVerified',
                b'EldenChargeControlReady', b'EldenChargeWritePending', b'EldenChargeReadbackMismatch',
                b'Y700PowerRegistryID', b'elden-clear-input-generation', b'EldenChargeInputGeneration',
                b'EldenChargeInputPort', b'EldenFirmwareProbeComplete', b'skin-mC', b'gpu-temp-deci-c', b'Y700Mirror'):
        assert key in binary, key
    job = plistlib.loads((root/'System/Library/LaunchAgents/org.erhai.boot-healthy.plist').read_bytes())
    assert job['RunAtLoad'] and job['LimitLoadToSessionType'] == ['LoginWindow', 'Aqua']
    assert job['ProgramArguments'] == ['/opt/erhai/bin/boot-switch', 'clear-attempts']
    assert (root/'opt/erhai/bin/boot-switch').is_file()


def stage_menu(tmp, *, powerkit=True):
    import desktop
    import project
    import project_owner
    root = tmp/'desktop'
    strip_streams(root, project_owner.listing(tmp/'project.img'), tmp/'menu-streams')
    sp.run(['codesign', '--verify', '--deep', '--strict', root/APP], check=True)
    shutil.copytree(root/APP, tmp/'original-status.app')
    desktop.build(tmp/'apps-exp', True, powerkit=powerkit)
    source = tmp/'apps-exp'/APP.name
    before, after = project.inventory(root/APP), project.inventory(source)
    changed = {k for k in before.keys() | after.keys() if before.get(k) != after.get(k)}
    allowed = {str(STATUS.relative_to(APP)), 'Contents/Info.plist'}
    assert changed <= allowed, changed
    if powerkit:
        assert str(STATUS.relative_to(APP)) in changed, 'missing PowerKit menu replacement'
    import y700_release as release
    info = plistlib.loads((source/'Contents/Info.plist').read_bytes())
    assert info['CFBundleVersion'] == info['CFBundleShortVersionString'] == release.VERSION
    assert info['Y700Release'] == release.SERIES
    for name in changed:
        shutil.copyfile(source/name, root/APP/name)
    if powerkit:
        check_app(root)
    else:
        sp.run(['codesign', '--verify', '--deep', '--strict', root/APP], check=True)
    print('PASS signed release menu, unmodified resources')


def write_menu(tmp, mount):
    assert mount.resolve() == mount
    for file in (APP/'Contents/Info.plist', STATUS):
        target = mount/file
        assert target.resolve() == target and target.stat().st_nlink == 1
        assert target.read_bytes() == (tmp/'original-status.app'/file.relative_to(APP)).read_bytes()
        target.write_bytes((tmp/'desktop'/file).read_bytes())
        target.chmod(0o755 if file == STATUS else 0o644)
    sp.run(['codesign', '--verify', '--deep', '--strict', mount/APP], check=True)


def verify_ota(tmp, boot, digest):
    tool = tmp/'ota/y700-ota'
    if not tool.exists():
        sp.run(['bash', ROOT/'y700_ota/build.sh', tool.parent], check=True)
    sp.run([tool, 'verify', boot, '--expected-sha256', digest], check=True)


def checksums(path):
    import hashlib
    files = sorted(p for p in path.rglob('*') if p.is_file() and p != path/'SHA256SUMS')
    result = []
    for file in files:
        assert not file.is_symlink() and file.resolve() == file
        result.append(f'{hashlib.sha256(file.read_bytes()).hexdigest()}  {file.relative_to(path)}\n')
    return ''.join(result)


def check_set(tmp, path, *, verified=None):
    from project import gate, sha
    tool = path/'tools/y700-ota'
    # A self-consistent manifest alone cannot identify a replacement CLI.
    import previous_release
    if verified and set(verified) == set(PROFILES) and all(previous_release.matches(item) for item in verified.items()):
        assert sha(tool.read_bytes()) == ARCHIVED_OTA
    else:
        assert tool.read_bytes() == (tmp/'ota/y700-ota').read_bytes(), 'OTA tool differs from local build'
    assert (tool.parent/'y700-ota-LICENSE.txt').read_bytes() == (ROOT/'LICENSES/legion-y700-gen4-macos.txt').read_bytes()
    if os.environ.get('Y700_TM03'):
        import shot
        import thermal
        historical = verified is not None and all(thermal.historical((name, verified[name]))
                                                   for name in PROFILES)
        app = tool.parent/'gop-shot'
        built = tmp/('archived-shot' if historical else 'shot')/'gop-shot'
        if not built.exists():
            shot.tool(ROOT.parent/'turnip-upstream-015', built.parent, historical=historical)
        assert app.read_bytes() == built.read_bytes(), 'gop-shot differs from local build'
        sp.run(['codesign', '--verify', '--strict', app], check=True)
    assert checksums(path) == (path/'SHA256SUMS').read_text()
    sp.run(['codesign', '--verify', '--strict', tool], check=True)
    identities = set()
    for name in PROFILES:
        boot = path/name/'EFI/DARWIN/BOOT.BIN'
        kc, _, rd, tc = gate.payload(boot)
        if verified is not None and sha(boot.read_bytes()) != verified[name]:
            raise ValueError('PowerKit BOOT changed after profile verification')
        identities.add((sha(kc), sha(rd), sha(tc)))
    assert len(identities) == 1
    print('PASS all four policies share KC, Project, seed and trust cache')


def finish_set(tmp, path):
    shutil.copytree(tmp/'ota', path/'tools')
    if os.environ.get('Y700_TM03'):
        shutil.copy2(tmp/'shot/gop-shot', path/'tools/gop-shot')
    shutil.copyfile(ROOT/'y700_ota/README.md', path/'tools/README.md')
    shutil.copyfile(ROOT/'y700_powerkit/README.md', path/'README.md')
    (path/'SHA256SUMS').write_text(checksums(path))
    check_set(tmp, path)
