# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Offline-only board integration. Always work on the already checked I copy."""
from pathlib import Path
import plistlib
import shutil
import subprocess as sp
import sys

ROOT = Path(__file__).resolve().parents[1]
CAMERA = ROOT/'y700_camera'


def run(*args):
    sp.run(args, cwd=ROOT, check=True)


def test():
    run(sys.executable, '-B', ROOT/'y700_ufs/write_booster.py', '--kernel')
    run('bash', CAMERA/'test.sh', '--calibrated')
    run(sys.executable, '-B', ROOT/'y700_touch_dma/candidate.py', '--kernel')
    run('bash', ROOT/'y700_dual/test_pan.sh')
    run(sys.executable, '-B', ROOT/'y700_dual/test_reconnect.py')
    run('bash', ROOT/'y700_dp/test.sh', '--dock-sleep')
    run('bash', ROOT/'y700_dual/test_power_telemetry.sh', '--estimates')


def camera_clients(install, desktop):
    # Match Project's /opt/erhai layout. Keep the existing LaunchDaemon,
    # whose executable path differs from the upstream /usr/local layout.
    import project_owner
    meta = project_owner.listing(desktop.parent/'project.img')
    root = desktop/'opt/erhai'
    targets = ('bin/erhai-camera', 'Applications/ErhaiCamera.app',
               'libexec/ErhaiCameraExtension.systemextension')
    job = desktop/'System/Library/LaunchDaemons/org.erhai.camera.extension.plist'
    assert plistlib.loads(job.read_bytes())['ProgramArguments'] == [
        '/opt/erhai/'+targets[2]+'/Contents/MacOS/ErhaiCameraExtension']
    streams = desktop.parent/'camera-provenance'
    streams.mkdir()
    for rel in targets:
        src = (install if rel.startswith('Applications/') else install/'usr/local')/rel
        dst = root/rel
        files = [src] if src.is_file() else [p for p in src.rglob('*') if p.is_file()]
        assert files and dst.exists()
        for path in files:
            target = dst if path == src else dst/path.relative_to(src)
            assert path.resolve() == path and target.resolve() == target
            assert target.is_file() and target.stat().st_nlink == 1
            entry = meta[str(target.relative_to(desktop))]
            assert entry['Links'] == '1' and entry['Mode'] == (
                '-rwxr-xr-x' if path == src or path.parent.name == 'MacOS' else '-rw-r--r--')
            # As in boot_image.check_project, 7zz materializes APFS xattrs as
            # extra files. Keep them outside the signed bundle for codesign.
            stream = target.with_name(target.name+':com.apple.provenance')
            if stream.exists():
                assert str(stream.relative_to(desktop)) not in meta
                assert stream.resolve() == stream and stream.is_file() and stream.stat().st_nlink == 1
                saved = streams/stream.relative_to(desktop)
                saved.parent.mkdir(parents=True, exist_ok=True)
                stream.rename(saved)
            shutil.copyfile(path, target)
            assert path.read_bytes() == target.read_bytes()
        run('codesign', '--verify', '--strict', '--verbose=2', dst)
    print('PASS paired CLI, application and CMIO signatures in extracted Project copy')


def install(w, k, desktop):
    import dock_sleep
    import power_telemetry
    sys.path.insert(0, str(ROOT))
    from y700_ufs import write_booster
    from y700_touch_dma import candidate as touch
    assert w.resolve() == w and k.resolve() == w/'native-kexts' and w != ROOT.parent/'work'
    write_booster.install(w)
    out = w/'calibrated'
    run('bash', CAMERA/'build.sh', out, '--calibrated')
    run(sys.executable, '-B', CAMERA/'audit.py', out)
    camera_clients(out/'install', desktop)
    shutil.copytree(out/'native-kexts', k, dirs_exist_ok=True)
    touch.install(w, k)
    dock_sleep.install(w, k)
    power_telemetry.install(w, k)


def verify(kc):
    from y700_touch_dma import candidate as touch
    touch.check_image(kc)
    for tag in (b'UfsWbSummary', b'UfsWbResumeChecks', b'native-ufs-wb', b'Y700LiveCalibration',
                b'Y700Native: mirror=', b'Y700Native: keyboard-route=', b'y700_touch_path',
                b'R3.3 keyboard and mirror viewport', b'Y700 DP: docked power key',
                b'Y700HostSleepGuard', b'Y700DPSleepGuard', b'Y700 DP: panel power notifications unavailable',
                b'Y700 PAN: awaiting port 0, requesting notifications again',
                b'Y700 PAN: recovery after fresh UCSI status, two replies outstanding',
                b'DP single-pipe release unconfirmed',
                b'DPU DSC8 FEC', b'2ppc/LM4+5', b'Y700EstimatedInputMw', b'Y700FirmwareManagedPower'):
        assert tag in kc, tag
    for tag in (b'native_ufs_esp_', b'elden_esp_rw_lease', b'elden-charge-ctrl', b'EldenChargeMode'):
        assert tag not in kc, tag
    print('PASS linked WriteBooster, paired camera, DMA touch, dock guard, dual-pipe DSC, read-only power')
