#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Check I + v0.15 graphics, optionally build or read back a local EFI file set."""
from pathlib import Path
import hashlib
import importlib.util
import json
import os
import plistlib
import shutil
import subprocess as sp
import sys
import tempfile
import tomllib
import board_firmware
import boot_policy
import refresh
import tm03
import shot

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
UP = ROOT.parent/'turnip-upstream-015'
INPUT = ROOT.parent/'turnip-inputs'
BASE = ROOT.parent/'peripheral-build/i'
REV = 'c5dee36fa8637bc6b558168fc0609f5ae8750547'
MANIFEST = '736fc66795c260da2d1326521eb51e64f2adb5efe2a8530b0be5147862df3a52'
# Reproduced twice before the TM03 overlay. Only version fields differ
# from the v0.17.0 combined kernel (see y700_build/README.md).
BASE_KC = '7b67805a0184686af00a1a73823a46c04cdcfad4054321df2d9bef33650fa09a'
BASE_PROJECT = '5b0f9d9cf5bbd826524b65bc11e7a0fc57a0f580dc66efa0291bb6ec80d2a957'
COMPILER = 'f5775f746d02857e6f1ace20d943bf94a41dfc41c8e7e0d53d972a3782c0da4d'
GPU = board_firmware.GPU
PLUGIN = 'TurnipMetal.bundle'


def output(*args):
    return sp.check_output(args, text=True).strip()


def run(*args, **kw):
    sp.run(args, check=True, **kw)


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def require_upstream():
    assert output('git', '-C', UP, 'rev-parse', 'HEAD') == REV
    assert not output('git', '-C', UP, 'status', '--porcelain')


def board_tests():
    run(sys.executable, '-B', HERE/'test_board_firmware.py')
    run(sys.executable, '-B', HERE/'test_video_firmware.py')
    run(sys.executable, '-B', HERE/'test_gpu_boot.py')
    run(sys.executable, '-B', HERE/'test_panel_board.py')
    run(sys.executable, '-B', HERE/'test_refresh_table.py')
    if os.environ.get('Y700_TM03'):
        run(sys.executable, '-B', HERE/'test_dock_idle.py')
        run(sys.executable, '-B', HERE/'test_dock_domain.py')
        run(sys.executable, '-B', HERE/'test_usb_route.py')
        run(sys.executable, '-B', HERE/'sensor_list.py')
        run(sys.executable, '-B', HERE/'stereo.py')
        run(sys.executable, '-B', HERE/'test_texture.py')
        run(sys.executable, '-B', HERE/'test_texture_bundle.py')


def media_tests(tmp):
    # The thermal model consumes the same staged headers as video.
    tm03.video_tests(tmp/'tm03')
    tm03.model_tests(tmp)
    shot.test(UP, tmp/'shot')


def gpu_tests(tmp):
    tests = tomllib.loads((UP/'tests/host-tests.toml').read_text())['test']
    extra = ('thermal-envelope-governor', 'metal-conformance') if os.environ.get('Y700_TM03') else ()
    for name in (*extra, 'metal-hazards', 'metal-retirement', 'metal-notifications', 'metal-coded-variants',
                 'gpu-device', 'gpu-bandwidth-votes', 'gpu-opp-policy', 'gpu-hang-recovery'):
        recipe, = [t['run'] for t in tests if t['name'] == name]
        out = tmp/name
        out.mkdir()
        if name == 'gpu-device':
            # Mach-O gives the mock method and its explicit asm alias the
            # same spelling. Rename just the mock and initialize the dummy
            # pointer target for Apple Clang, retaining -Werror and sanitizers.
            test = 'drivers/soc/gpu/tests/gpu-device.cpp'
            source = (UP/test).read_text()
            assert source.count('int unknown;') == recipe.count(test) == 1
            (out/'model.cpp').write_text(source.replace('int unknown;', 'int unknown = 0;'))
            recipe = recipe.replace(test, '-DdeviceCacheForAccelerator=hostDeviceCacheForAccelerator "$OUT/model.cpp"')
        run('bash', '-euc', recipe, cwd=UP, env=dict(os.environ, OUT=str(out)))
        print('PASS', name)
    run('/usr/bin/clang++', '-std=c++17', '-Wall', '-Wextra', '-Werror',
        '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
        '-I', UP/'drivers/soc/gpu', '-I', UP/'drivers/common/include',
        HERE/'test_frame.cpp', '-o', tmp/'test_frame')
    run(tmp/'test_frame')


def host_tests(tmp):
    board_tests()
    if os.environ.get('Y700_TM03'):
        media_tests(tmp)
    gpu_tests(tmp)


def display_models(tmp):
    """Exercise the staged source without a kernel collection or a board image."""
    import panel
    import external
    import test_bands
    out = tmp/'panel'
    panel.prepare(out, UP)
    panel.test(out)
    work = tmp/'dp'
    work.mkdir()
    for script in (ROOT/'y700_usb3/coexist/qhd240/dsc8/prepare.py', ROOT/'y700_dp/live.py'):
        run(sys.executable, '-B', script, work, cwd=script.parent)
    run(sys.executable, '-B', HERE/'display.py', work, UP)
    panel.check_headers(out, work, *([tmp] if refresh.panel_flags() else []))
    for src in (UP/'drivers/soc/gpu/GpuFrame.h', out/'SurfacePixels.h',
                out/'DpuUbwc.h', panel.I/'DpuHw.h'):
        shutil.copyfile(src, work/src.name)
    external.prepare(work)
    external.test(work)
    if os.environ.get('Y700_TM03'):
        import test_color
        import test_cursor_queue
        import test_cursor_dirty
        test_color.frames(work)
        test_cursor_queue.test(work, (work/'Internal.cpp').read_text())
        test_cursor_dirty.test(out, (work/'Internal.cpp').read_text())
    test_bands.test(work, (work/'Internal.cpp').read_text())
    test_bands.test(work, (work/external.GOP).read_text(), external=True)


def inputs(tmp):
    manifest = INPUT/'prebuilt-manifest.json'
    assert digest(manifest) == MANIFEST
    release = json.loads(manifest.read_bytes())
    assert release['version'] == '0.15.0'
    for name, members in [('kernel', ['native-kexts/Sm8750Gpu.json', 'native-kexts/Sm8750Gpu']),
                          ('userland', ['graphics'])]:
        meta = release['archives'][name]
        path = INPUT/meta['filename']
        assert path.stat().st_size == meta['bytes'] and digest(path) == meta['sha256']
        if name == 'kernel' and os.environ.get('Y700_TM03'):
            members += ['native-kexts/Sm8750Thermal.json', 'native-kexts/Sm8750Thermal']
        run('tar', '-xf', path, *members, cwd=tmp)
    spec = json.loads((tmp/'native-kexts/Sm8750Gpu.json').read_bytes())
    source = json.loads((UP/'drivers/soc/gpu/Sm8750Gpu.json').read_bytes())
    stem = '/build/native-kexts/Sm8750Gpu/coalesced/'
    assert spec == dict(source, objects=stem+'objects.json')
    objects = tmp/'native-kexts/Sm8750Gpu/coalesced'
    names = json.loads((objects/'objects.json').read_bytes())
    assert len(names) == 50 and sorted(names) == sorted(stem+p.name for p in objects.glob('*.o'))
    assert names.count(stem+'VendorFirmware.o') == 1
    assert 'arm64e' in output('file', objects/'GpuDevice.o')
    assert '_sm8750_gpu_frame_wait' in output('llvm-nm', '-g', objects/'Sm8750Gpu.o')
    return spec['personalities']['AGXAccelerator']


def desktop(tmp, project, personality, expected_project=BASE_PROJECT, *, verifying=False):
    # Exercise the replacement in an extracted copy of I. Keep the signed
    # plug-in together with its own compiler, shader identity and helper.
    packed = BASE/'combined/project.packed'
    assert digest(packed) == expected_project
    img, root = tmp/'project.img', tmp/'desktop'
    img.write_bytes(project.unpack(packed.read_bytes()))
    before = project.extract(img, root)
    extensions = root/'System/Library/Extensions'
    helpers = root/'opt/erhai/libexec'  # I keeps the helpers here, as does its launchd job.
    old = extensions/'NativeAdrenoMetal.bundle'
    assert (old/'Contents/MacOS/libvulkan_freedreno.dylib').is_file()
    assert old.resolve() == old and not (extensions/PLUGIN).exists()
    old.rename(tmp/'original.bundle')
    graphics = tmp/'graphics'
    if os.environ.get('Y700_TM03') and not verifying:
        import texture_bundle
        bundle = texture_bundle.install(graphics/PLUGIN, extensions/PLUGIN)
    else:
        bundle = shutil.copytree(graphics/PLUGIN, extensions/PLUGIN)
    probe = helpers/'erhai-metal-probe'
    assert probe.is_file() and digest(helpers/'adreno-firmware') == digest(graphics/'adreno-firmware')
    probe.rename(tmp/'original-probe')
    shutil.copyfile(graphics/probe.name, probe)
    probe.chmod(0o755)
    contents = bundle/'Contents'
    info = plistlib.loads((contents/'Info.plist').read_bytes())
    assert info['CFBundleIdentifier'] == 'org.erhai.TurnipMetal'
    assert info['CFBundleExecutable'] == personality['MetalPluginName'] == 'TurnipMetal'
    assert info['NSPrincipalClass'] == personality['MetalPluginClassName'] == 'TurnipMetalDevice'
    assert (contents/'Resources/compiler.identity').read_bytes().hex() == COMPILER
    executable = contents/'MacOS/TurnipMetal'
    for p in (probe, executable, contents/'Resources/libAdrenoCompiler.dylib'):
        assert 'arm64e' in output('file', p)
        run('codesign', '--verify', '--strict', p)
        assert 'libvulkan_freedreno' not in output('otool', '-L', p)
    run('codesign', '--verify', '--deep', '--strict', bundle)
    after = project.inventory(root)
    for path in set(before) | set(after):
        if before.get(path) != after.get(path):
            assert path.startswith(('System/Library/Extensions/NativeAdrenoMetal.bundle/',
                                    'System/Library/Extensions/TurnipMetal.bundle/')) or root/path == probe
    assert not any('NativeAdrenoMetal' in p or 'libvulkan_freedreno' in p for p in after)
    print('PASS I project copy, signed arm64e TurnipMetal, matching compiler, probe and firmware loader')


def check_combined_kernel(kc, version):
    if (version != '0.17.1' or hashlib.sha256(kc).hexdigest() != BASE_KC
            or b'NativeAdrenoMetalDevice' not in kc):
        raise ValueError('expected the complete pre-TM Y700 I 0.17.1 kernel collection')


def link(tmp, build, personality, w, kc, *, ports, powerkit):
    from additions import check_calls
    check_combined_kernel(kc, build.release.VERSION)
    print('PASS exact I kernel collection before graphics swap')
    k = w/'native-kexts'
    if ports:
        ports.install(w, k, tmp/'desktop')
    (k/GPU).rename(w/'original-gpu')
    if os.environ.get('Y700_TM03'):
        import stereo
        stereo.check_object(k)
        tm03.install(tmp/'tm03', k)
    shutil.copytree(tmp/'native-kexts'/GPU, k/GPU)
    shutil.copyfile(tmp/'native-kexts/Sm8750Gpu.json', k/'Sm8750Gpu.json')
    board_firmware.install(w/'original-gpu', k/GPU, tmp/'desktop')
    from display import check_band_worker
    display = tmp/'display'
    import panel
    panel.build(tmp/'panel', UP)
    flip = tmp/'panel/DpuFlip.o'
    check_calls(flip)
    assert b'___chkstk_darwin' not in flip.read_bytes()
    run('bash', ROOT/'y700_dp/build.sh', display, UP, *(['--dock-sleep'] if ports else []))
    cold = [w/'cold-panel'] if powerkit else []
    timing = [tmp] if refresh.panel_flags() else []
    panel.check_headers(tmp/'panel', display, *cold, *timing)
    panel.install(tmp/'panel', k)
    refresh.install(tmp, build, k)
    refresh.verify_mode_block(display/'NativeGopDisplay.o', k/'NativeGopDisplay/Y700RefreshGop.o')
    dp = k/'Sm8750Dp'
    entries = json.loads((dp/'objects.json').read_bytes())
    for unit in ('Sm8750Dp', 'Sm8750DpBridge', 'Sm8750DpOut'):
        obj = display/(unit+'.o')
        if unit == 'Sm8750DpOut' and os.environ.get('Y700_TM03'):
            assert '_y700_bw_dp' in output('llvm-nm', '-u', obj).split()
        assert entries.count('/build/native-kexts/Sm8750Dp/'+obj.name) == 1
        check_calls(obj)
        assert b'___chkstk_darwin' not in obj.read_bytes()
        shutil.copyfile(obj, dp/obj.name)
    for name in ('NativeGopDisplay', 'Y700ExternalDisplay'):
        obj = display/(name+'.o')
        check_band_worker(obj)
        check_calls(obj)
        data = obj.read_bytes()
        assert b'sm8750-gpu-frame' in data
        assert all(tag not in data for tag in (b'native-adreno-fences', b'native-adreno-display-hold',
                                               b'sm8750-gpu-fence-wait', b'___chkstk_darwin'))
        usage = [int(row.split('\t')[1]) for row in obj.with_suffix('.su').read_text().splitlines()]
        assert max(usage) < 4096
        print('PASS', name, 'frame ABI, maximum static stack', max(usage))
        shutil.copyfile(obj, k/'NativeGopDisplay'/obj.name)
    log = tmp/'collection.log'
    try:
        candidate = build.link_prepared(w, log, 'combined', w/'y700-release', w/'accessories')
    except sp.CalledProcessError:
        if log.exists():
            print(*log.read_text().splitlines()[-5:], sep='\n')
        raise
    check_kernel(build.release, candidate, tmp/'desktop', personality, touch_dma_base=kc if ports else None,
                 video_core=tmp/'tm03'/(board_firmware.VIDEO+'.o'))
    if ports:
        ports.verify(candidate)
        if os.environ.get('Y700_TM03'):
            import dock_sleep
            dock_sleep.verify_idle(k)
    return candidate


def check_panel_tables(segments):
    for module in ('NativeGopDisplay', 'Sm8750Dpu'):
        refresh.verify_table(segments[module, b'__TEXT'][1], module)
    dpu = segments['Sm8750Dpu', b'__TEXT'][1]
    if b'Y700ColdPanelReady' in dpu:
        assert (b'INTF timing unreadable' in dpu) == bool(refresh.panel_flags())


def check_kernel(release, candidate, desktop, personality, *, touch_dma_base=None, archive=None, video_core=None,
                 legacy_base=False):
    import previous_release
    version = release.PREVIOUS if previous_release.matches(archive) else release.VERSION
    release.check_collection(candidate, touch_dma_base=touch_dma_base, version=version,
                             base_version=release.PREVIOUS if legacy_base else version)
    assert b'NativeAdrenoMetalDevice' not in candidate
    for tag in (b'TurnipMetalDevice', b'sm8750-gpu-frame', b'y700_cursor_path', b'Y700ActiveRefreshHz',
                b'Y700Refresh:', b'Y700ExternalDisplay', b'sm8750_dpu_idle_counts', b'Y700 UBWC VIG0/1',
                b'Y700 UBWC first latch', b'Sm8750DpExtFrame', b'ext-ubwc-active', b'UBWC error on DMA%u',
                b'ext-ubwc-iova', b'ext-ubwc-direct', b'DP IOSurface retirement failed',
                b'ext-ubwc-pool-bytes', b'ext-ubwc-frame-bytes',
                b'Y700 DP UBWC %ux%u bank', b'DP mapping retirement unconfirmed'):
        assert tag in candidate, tag
    i = candidate.index(b'<key>_PrelinkInfoDictionary</key>')
    rows = plistlib.loads(candidate[candidate.rindex(b'<plist', 0, i):candidate.index(b'</plist>', i)+8])
    gpu, = [row for row in rows['_PrelinkInfoDictionary']
            if row['CFBundleIdentifier'] == personality['CFBundleIdentifier']]
    assert gpu['_PrelinkExecutableLoadAddr'] and 'com.apple.iokit.IOSurface' in gpu['OSBundleLibraries']
    assert gpu['IOKitPersonalities']['AGXAccelerator'] == personality
    segments = dict(tm03.segments(candidate, include_kernel=True))
    board_firmware.verify(candidate, desktop, segments)
    if os.environ.get('Y700_TM03'):
        tm03.verify(candidate, archive, video_core=video_core)
        if touch_dma_base is not None:
            import dock_sleep
            dock_sleep.verify_reason(segments, archive)
    boot_policy.verify_graphics(segments[GPU, b'__TEXT'][1], segments['com.apple.kernel', b'__TEXT_EXEC'][1])
    if os.environ.get('Y700_TM03'):
        import stereo
        stereo.verify(segments[stereo.MODULE, b'__TEXT'][1])
        check_panel_tables(segments)
        board_firmware.verify_display_segments(segments)
    print('PASS paired GPU, both displays and I peripherals')


def main():
    if not __debug__:
        raise RuntimeError('assertions required')
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group()
    group.add_argument('--tools', type=Path, metavar='NEW_DIR', help='build the TM03 panel PNG utility only')
    group.add_argument('--host-only', action='store_true', help='run host tests (--ports also needs the local DP ABI input)')
    group.add_argument('--boot', type=Path, metavar='NEW_DIR', help='write a checked local candidate')
    group.add_argument('--verify', type=Path, metavar='DIR', help='read back without a KC rebuild (rebuild the current menu and any PowerKit tools)')
    parser.add_argument('--rebuilt-i', action='store_true', help='revalidate a local factory I build')
    parser.add_argument('--ports', action='store_true', help='test or trial-link the board ports without publishing')
    parser.add_argument('--powerkit', choices=('safe', 'charge', 'panel', 'full', 'all'),
                        help='build TB322FC sleep, charging and local OTA under the chosen boot policy')
    parser.add_argument('--tm03', action='store_true', help='enable TM03 video, display/CPU bandwidth and panel diagnostics')
    experiments = parser.add_mutually_exclusive_group()
    experiments.add_argument('--panel-144', action='store_true',
                             help='add the TB322FC 144 Hz timing to the TM03 panel candidate')
    experiments.add_argument('--touch-dma-burst', action='store_true',
                             help='try bounded 4 KiB DMA firmware writes on the TM03 touch pair')
    experiments.add_argument('--touch-gpio-control', action='store_true',
                             help='keep GPIO with the same TM03 panel/full sleep policy for comparison')
    args = parser.parse_args()
    os.environ.pop('Y700_TOUCH_VARIANT', None)
    if args.touch_dma_burst or args.touch_gpio_control:
        if not args.tm03 or args.tools or not (args.powerkit in ('panel', 'full') or (args.ports and args.host_only)):
            parser.error('touch experiments require --tm03 and either --powerkit panel/full or --ports --host-only')
        os.environ['Y700_TOUCH_VARIANT'] = 'burst' if args.touch_dma_burst else 'gpio'
    os.environ.pop('Y700_TM03_PANEL_144', None)
    if args.panel_144:
        if not args.tm03 or args.tools:
            parser.error('--panel-144 requires --tm03 and a display build or test')
        os.environ['Y700_TM03_PANEL_144'] = '1'
    os.environ.pop('Y700_TM03', None)
    if args.tm03:
        os.environ['Y700_TM03'] = '1'
    ports = None
    if args.powerkit:
        if args.ports:
            parser.error('--ports and --powerkit are separate integrations')
        sys.path.insert(0, str(ROOT))
        sys.path.insert(0, str(ROOT/'y700_peripherals'))
        from y700_powerkit import integration as ports
    if args.ports:
        if args.boot or args.verify:
            parser.error('--ports is for offline tests or a trial link only')
        import ports
    if args.rebuilt_i and args.host_only:
        parser.error('--rebuilt-i requires a local build')
    os.umask(0o077)
    if not args.host_only:
        os.environ['PATH'] = str(ROOT.parent/'bin') + os.pathsep + os.environ['PATH']
    if args.boot:
        if args.boot.exists() or args.boot.is_symlink() or ROOT in args.boot.resolve().parents:
            parser.error('choose a new output directory outside the repository')
    require_upstream()
    with tempfile.TemporaryDirectory(prefix='y700-turnip-') as folder:
        tmp = Path(folder).resolve()
        if args.tools:
            if not args.tm03 or args.powerkit or args.ports or args.rebuilt_i or ROOT in args.tools.resolve().parents:
                parser.error('--tools requires --tm03 alone and a new directory outside this repository')
            app = shot.tool(UP, tmp/'shot')
            args.tools.mkdir()
            shutil.copy2(app, args.tools/app.name)
            return
        if not args.verify:
            refresh.prepare(tmp, powerkit=bool(args.powerkit))
            host_tests(tmp)
        if args.host_only:
            if ports:
                ports.test()
            display_models(tmp)
            print('PASS TurnipMetal host models,', 'board ports and arm64e builds' if ports else 'public sources only')
            return
        sys.path.insert(0, str(ROOT/'y700_peripherals'))
        os.environ['Y700_BUILD_OUT'] = str(tmp)
        for name in ('private', 'camera', 'perf'):
            (tmp/name).symlink_to((BASE/name).resolve(), target_is_directory=True)
        personality = inputs(tmp)
        import project
        import boot_image
        boot_id, project_id = boot_image.BASE_BOOT, BASE_PROJECT
        if args.rebuilt_i:
            sys.path.insert(0, str(ROOT/'y700_build'))
            import receipt
            boot_id, project_id = receipt.reload(BASE, BASE_KC)
        desktop(tmp, project, personality, project_id, verifying=bool(args.verify))
        boot_image.stage_release(tmp, BASE, args.verify, args.powerkit, boot_id)
        if args.verify:
            return boot_image.readback(tmp, BASE, args.verify.resolve(), personality, check_kernel,
                                       expected_boot=boot_id, powerkit=args.powerkit)
        spec = importlib.util.spec_from_file_location('i_build', ROOT/'y700_peripherals/build.py')
        build = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(build)
        kernel = build.main('combined', inspect=lambda w, kc: link(
            tmp, build, personality, w, kc, ports=ports, powerkit=args.powerkit))
        if args.boot:
            boot_image.create(tmp, BASE, build, kernel, args.boot.resolve(), personality, check_kernel,
                              expected_boot=boot_id, powerkit=args.powerkit)
        else:
            print('PASS offline link only, no EFI written')


def source_arguments(argv):
    # A bare command or 1.3 source subcommand is source-only. Older
    # model/production entry points retain their separate explicit namespace.
    namespaces = {'--tm100': 'v100', '--tm110': 'v110', '--tm120': 'v120', '--tm130': 'v130'}
    if argv and argv[0] in namespaces:
        return namespaces[argv[0]], argv[1:] or ['--help']
    # A modern source action must NOT fall into the old image parser even
    # if someone appends a historical argument such as --boot.
    source_actions = {'stage', 'bugs', 'gpu', 'display', 'peripherals', 'systems', 'air', 'board'}
    if argv and argv[0] in source_actions:
        return 'v130', argv
    # Stable specialized tools keep their original pins and definitions.
    if argv and argv[0] in {'native','bluetooth','virt','hidpi','frame-profile'}:
        return 'v120', argv
    legacy = {
        '--tm03', '--host-only', '--tools', '--boot', '--verify',
        '--rebuilt-i', '--ports', '--powerkit', '--panel-144',
        '--touch-dma-burst', '--touch-gpio-control',
    }
    if any(arg.partition('=')[0] in legacy for arg in argv):
        return None
    return 'v130', argv or ['--help']


if __name__ == '__main__':
    source = source_arguments(sys.argv[1:])
    if source is not None:
        namespace, args = source
        raise SystemExit(sp.call([sys.executable, '-B', str(HERE/namespace/'run.py'), *args]))
    main()
