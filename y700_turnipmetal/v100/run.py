#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Stage and exercise the source-only 1.0 FC GPU candidate, never a system image."""
import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import subprocess as sp
import tarfile
import tomllib
import stage_inventory
import strictlog

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
PINS = tomllib.loads((HERE / 'inputs.toml').read_text())
G = Path('drivers/soc/gpu')
A = G / 'Sm8750Gpu/adreno830'
B = Path('drivers/board/erhai/gpu')
SYSTEM = ('LICENSE', 'LICENSES', 'NOTICE', 'pins/turnipmetal.lock.toml', 'pins/kernel-build.lock.toml', 'tests/host-tests.toml',
          'tools/build-support/turnipmetal.py', str(G), 'drivers/common/include',
          'drivers/common/rpmh', 'drivers/soc/thermal', 'drivers/soc/ufs', 'drivers/soc/video/VideoLoad.h','drivers/soc/video/VideoSession.h','drivers/soc/video/VideoEncSession.h','drivers/soc/video/Sm8750Video.cpp','drivers/soc/video/LICENSE','drivers/soc/audio/Sm8750Audio/AudioPcm.h','drivers/soc/video/VideoStreamState.h','drivers/soc/wifi/Sm8750Wifi/Sm8750Wifi.cpp','drivers/soc/bluetooth/tests/sleep_resume_host.cpp', 'drivers/soc/usb/Sm8750Dwc3/Sm8750Dwc3.cpp','drivers/soc/usb/Sm8750Dwc3/tests/usb_sleep_ask_host.cpp', str(B))
TOK = ('kernel','page-tables','hazards','retirement','notifications','pipeline-variants','memoryless-pool','conformance','build-trees')


def fail(msg):
    raise ValueError(msg)


def digest(p):
    return hashlib.sha256(p.read_bytes()).hexdigest()


def git(repo, *args):
    return sp.check_output(['git','-C',repo,*args])


def extract(repo, key, dest, paths=()):
    pin = PINS[key]['commit']
    if git(repo,'rev-parse','HEAD').decode().strip() != pin:
        fail(f'{key}: wrong checkout, expected {pin}')
    # Export only content-addressed tracked files. No build artifact, dirty
    # working-tree change, local hook or user's ignored file is an input.
    data = git(repo,'archive',pin,'--',*paths)
    dest.mkdir()
    with tarfile.open(fileobj=io.BytesIO(data),mode='r:') as ar:
        ar.extractall(dest,filter='data')


def run(*args,cwd=None,env=None,timeout=600):
    sp.run(list(map(str,args)),cwd=cwd,env=env,check=True,timeout=timeout)


def stage(args, folder):
    s,t = folder/'soc',folder/'turnipmetal'
    extract(args.system,'system',s,SYSTEM)
    extract(args.turnipmetal,'turnipmetal',t)
    for lock,key in [(s/'pins/turnipmetal.lock.toml','turnipmetal'),(t/'pins/mesa.lock.toml','mesa')]:
        if tomllib.loads(lock.read_text())['source'] != PINS[key]:
            fail('inconsistent transitive pin: '+str(lock))
    sdk=tomllib.loads((s/'pins/kernel-build.lock.toml').read_text())['mac_sdk']
    if (sdk['directory'],sdk['settings_sha256'])!=(PINS['target']['mac_sdk'],PINS['target']['settings_sha256']):
        fail('changed source SDK pin')
    # These are source headers (including only names/lengths/digests), not FW.
    # Mesa otherwise discovers the host's optional SPIRV-Tools library and
    # leaves disassembler symbols in libturnip.a. Upstream's explicit final
    # link does not link that optional library. This does not disable SPIR-V.
    backend=t/'tools/metal_backend.py'
    needle="'display-info=disabled xlib-lease=disabled default_library=static'"
    text=backend.read_text()
    if text.count(needle)!=1: fail('unexpected Mesa build recipe')
    backend.write_text(text.replace(needle,"'spirv-tools=disabled display-info=disabled xlib-lease=disabled default_library=static'"))
    # Do not run the sparse-bind handler for ordinary non-bind jobs. Bind
    # admission already rejects zero ranges. No skipping checks for bind jobs.
    fake=t/'tests/backend/fake_kernel.cpp'
    data=fake.read_text()
    needle='        if (!job.ranges.empty()) bind(job);'
    if data.count(needle)!=1: fail('fake-kernel dispatch changed')
    # The paired pin already includes Mesa 0057 and the empty-bind check.
    # Retain only the FC dynarray and non-indexed draw fixes in 9001.
    run('git', 'apply', '--no-index', '--whitespace=error', HERE/'memoryless.patch', HERE/'compiler-jobs.patch', cwd=t)
    # The model allocates 4 KiB GPU pages even on a 16 KiB Darwin host.
    # MADV_DONTNEED does not guarantee zero-filled bytes there. This changes
    # the test double only, keeping its allocation and all assertions intact.
    host = t/'tests/kernel/GpuHost.h'
    body = host.read_text()
    advice = '        madvise(bytes,size,MADV_DONTNEED);             /* zeros, and resident only where it is used */'
    if body.count(advice) != 1: fail('changed model page allocator')
    host.write_text(body.replace(advice, '#ifdef __APPLE__\n        std::memset(bytes,0,size);\n#else\n' +
                                 advice + '\n#endif'))
    patch='9001-fc-empty-work.patch'
    shutil.copyfile(HERE/patch,t/'mesa'/patch)
    series=t/'mesa/series'
    series.write_text(series.read_text().rstrip()+'\n'+patch+'\n')
    # Clang correctly rejects implicit narrowing in a designated initializer.
    # bit_size is unsigned; keep its byte-alignment calculation unsigned too.
    gpu_lab=t/'tests/compiler/gpu.cpp'; body=gpu_lab.read_text()
    expr='.align_mul = op->def.bit_size / 8)'
    if body.count(expr)!=1: fail('software shader lab alignment site changed')
    gpu_lab.write_text(body.replace(expr,'.align_mul = op->def.bit_size / 8u)'))
    # The public Rig is a process-global singleton (surface registry and
    # service callbacks), but its backing storage is per-test. Release that
    # registry and join registered host workers before the owning scope ends.
    # Never apply this fixture change to production kernel source.
    rig=t/'tests/kernel/GpuRig.h'; body=rig.read_text()
    init='        current()=this;'
    fini='    ~Rig() {rings.stop();while(HostRunCalls(true)) {}}   /* no call comes later */'
    if body.count(init)!=1 or body.count(fini)!=1: fail('unrecognized host fixture lifetime')
    rig.write_text(body.replace(init,'        CHECK(!current()); current()=this;').replace(fini,
        '    ~Rig() {rings.stop();while(HostRunCalls(true)) {} surfaces().clear(); '
        'while(HostRunCalls(true)) {} HostShutdown(); CHECK(current()==this); current()=nullptr;}'))
    # The never-idle desktop fixture repeats the same immutable command.
    # Reallocating its BO on each submission exhausted the model's 65,536
    # handles before slower clients could run. Leave the scheduler, timing,
    # depth and per-client assertions unchanged.
    rings = s/G/'tests/a830-rings.cpp'
    body = rings.read_text()
    anchor = '    std::list<Client> clients;'
    busy = 'while(rig.onRing(A830Rings::Desktop)<2)server.submit(sq.handle,{{server.ib(3)}});'
    if body.count(anchor)!=1 or body.count(busy)!=1: fail('changed A830 desktop fixture')
    body = body.replace(anchor, '    const GpuIb desktopWork=server.ib(3);\n'+anchor)
    rings.write_text(body.replace(busy,busy.replace('server.ib(3)','desktopWork')))
    import metal4
    metal4_units=metal4.stage(t)
    board = PINS['board']
    for name,key in [('ErhaiGpuInputs.h','gpu_tables'),('StockFirmware.h','stock_firmware_header')]:
        p=ROOT/'y700-macos/drivers/soc/gpu/erhai'/name
        if digest(p)!=board[key]:
            fail('unknown FC board input: '+name)
        shutil.copyfile(p,s/B/name)
    # Reserve by default even when the assembler does not supply the setting.
    # Refuse silent drift in this exact FC configuration; no OEM tables changed.
    glue=s/G/'Sm8750Gpu/board/Sm8750GpuBoard.cpp'
    line='b->render_reserve_mib = argument("sm8750-gpu-mem-ws-reserve-mib", 0);'
    if glue.read_text().count(line)!=1: fail('board glue changed')
    glue.write_text(glue.read_text().replace(line,
        f'b->render_reserve_mib = {int(board["ws_reserve_mib"])};  // TB322FC I profile, MiB'))
    display=folder/'y700_display'
    (display/'v100').mkdir(parents=True)
    for n in ('Bandwidth.inc','Bandwidth.h','v100/SplitScanout.h'):
        shutil.copyfile(HERE.parent/n,display/n)
    # Explicit opt-in inside the candidate; old TM03 always retains three slots.
    inc=display/'Bandwidth.inc'
    inc.write_text('#define Y700_TM100_SPLIT_VOTES 1\n'+inc.read_text())
    # No old prelinked client may submit CPU traffic as external or storage.
    # The symbol names are private to this candidate. Every importing client
    # must rebuild; do not alias these back to unversioned 3-slot exports.
    vote_header=s/'drivers/common/include/Sm8750Bandwidth.h'
    guard='#define SM8750_BANDWIDTH_H'
    raw=vote_header.read_text()
    if raw.count(guard)!=1: fail('changed bandwidth ABI header')
    vote_header.write_text(raw.replace(guard,guard+'\n#define sm8750_bandwidth y700_tm100_bandwidth5_vote\n#define sm8750_bandwidth_settle y700_tm100_bandwidth5_settle'))
    for n in ('Frame.h','Layout.h'):
        shutil.copyfile(HERE.parent/n,display/n)
    import usb
    usb_unit=usb.stage(ROOT,s,folder/'y700_dwc3')
    import keyboard
    key_unit=keyboard.stage(ROOT,HERE,folder/'y700_k1')
    import haptic
    haptic_chip,haptic_unit=haptic.stage(ROOT,HERE,folder/'y700_haptics')
    import fc_radio
    bt=fc_radio.stage(ROOT,folder/'fc_bluetooth')
    import storage
    ufs=storage.stage(ROOT,s,folder/'fc_ufs')
    import wifi_candidate
    wifi=wifi_candidate.stage(ROOT,args.system,folder/'fc_wifi')
    import video_candidate
    vpu=video_candidate.stage(ROOT,folder/'fc_video')
    import audio_candidate
    audio=audio_candidate.stage(ROOT,folder/'fc_audio')
    import camera_candidate
    camera=camera_candidate.stage(ROOT,folder/'fc_camera')
    import touch_candidate
    touch=touch_candidate.stage(ROOT,args.system,folder/'fc_touch')
    import pen_charger_candidate
    pen_charger=pen_charger_candidate.stage(ROOT,args.system,folder/'fc_pen_charger')
    import power_candidate
    power_candidate.stage(folder/'fc_power')
    import sensor_candidate
    sensor=sensor_candidate.stage(ROOT,args.system,folder/'fc_sensor')
    # Preserve third-party provenance even in isolated source directories.
    notices=folder/'provenance'; notices.mkdir()
    for n in ('LICENSE','NOTICE'):
        shutil.copyfile(ROOT/n,notices/n)
    shutil.copytree(ROOT/'LICENSES',notices/'Y700-LICENSES')
    (folder/'y700_dwc3/LICENSE').write_bytes(git(ROOT,'show',usb.HEAD+':y700-macos/drivers/soc/usb/Sm8750Dwc3/LICENSE'))
    if args.mesa: extract(args.mesa,'mesa',folder/'mesa',('include','docs/license.rst'))
    (folder/'candidate.json').write_text(json.dumps({
        'status':'source-only; not bootable or device validated',
        'fc_wifi_26C91': {file: digest(wifi/file) for file in ('Sm8750Wifi/WifiSta.h',
            'Sm8750AirLink/Sm8750SkywalkQueues.cpp','Sm8750AirLink/Sm8750AirLinkInterface.cpp',
            'abi/26C91-mac17j.json','board-header.py','WifiFirmware.cpp')},
        'fc_camera': {file: digest(camera/file) for file in ('Sm8750Camera.cpp','CameraPower.h','EldenSensor.h')},
        'fc_power': {file: digest(folder/'fc_power'/file) for file in ('ErhaiPower.cpp','PowerSource.cpp','PowerValues.h')},
        'inputs':PINS,'fc_video_decoder_sha256':digest(vpu/'VideoSession.h'),'fc_video_vt_sha256':digest(vpu/'vt/Sm8750VideoVTHost.cpp'),'fc_video_spare_policy_sha256':digest(vpu/'vt/SpareSurfaceCredits.h'),'fc_audio_volume_sha256':digest(audio/'OutputVolume.h'),'fc_audio_amplifier_sha256':digest(audio/'Aw88261.cpp'),'fc_camera_stream_sha256':digest(camera/'CameraStream.h'),'fc_touch_driver_sha256':digest(touch),'fc_touch_pen_deadline_sha256':digest(touch.parent/'FcPenRange.h'),'fc_pen_charger_sha256':digest(pen_charger/'PenChargerSession.h'),'fc_sensor_watch_sha256':digest(sensor),'fc_sensor_wake_sha256':digest(sensor.parent/'FcSensorWake.h'),'fc_wifi_driver_sha256':digest(wifi/'Sm8750Wifi/Sm8750Wifi.cpp'),'fc_ufs_queue_sha256':digest(ufs/'UfsAsyncQueue.h'),'fc_ufs_driver_sha256':digest(ufs/'NativeUfs.cpp'),'fc_ufs_lease_sha256':digest(ufs/'StorageVote.h'),'memoryless': {file: digest(t/file) for file in ('driver/MemorylessPool.h','driver/Device.mm')},
        'metal4_candidate':{p.relative_to(t).as_posix():digest(p) for p in metal4_units},'gpu_abi_sha256':digest(t/'gpu_abi.h'),
        'shader_abi_sha256':digest(t/'shader_abi.h'),
        'mesa_patch_sha256':digest(t/'mesa'/patch),'fake_kernel_sha256':digest(fake),'gpu_lab_sha256':digest(gpu_lab),'host_rig_sha256':digest(rig),'mesa_recipe_sha256':digest(backend),'board_glue_sha256':digest(glue),'five_slot_header_sha256':digest(vote_header),
        'fc_bluetooth_driver_sha256':digest(bt/'Sm8750Bluetooth.cpp'),'fc_bluetooth_uart_sha256':digest(bt/'BtBringup.h'),'fc_bluetooth_tx_policy_sha256':digest(bt/'H4TxPolicy.h'),'fc_bluetooth_hci_sha256':digest(bt/'ErhaiBtHciShim.h'),'fc_bluetooth_scan_policy_sha256':digest(bt/'LeScanPolicy.h'),'haptic_pair_sha256':digest(haptic_chip),'haptic_pulse_sha256':digest(haptic_unit),'fc_k1_sha256':digest(key_unit),'fc_usb_sleep_sha256':digest(usb_unit),'fc_usb_log_sha256':digest(usb_unit.parent/'LogCursor.h'),'display_adapter_sha256':digest(display/'v100/SplitScanout.h')},indent=2)+'\n')
    return s,t


def paired_votes(s,source,d,flags,cc,cxx,negative=False):
    p=s/A/'platform/sm8750'
    run(cc,'-std=c11',*flags,'-c',p/'Sm8750Rpmh.c','-o',d/'rpmh.o')
    import vote_clients
    fc_ufs=source/'fc_ufs/y700-macos/drivers/soc/ufs'
    peers=(*vote_clients.make(s,d),vote_clients.fc_methods(fc_ufs,d))
    vote_clients.guard(cxx,s,d)
    def link(src,exe):
        run(cxx,'-std=c++23',*flags,'-pthread','-I',fc_ufs,'-I',s/'drivers/soc/thermal',*src,HERE/'board-test.cpp',HERE/'provider-test.cpp',
            p/'Sm8750BandwidthVotes.cpp',d/'rpmh.o','-o',exe)
    link(peers,d/'votes');run(d/'votes')
    if negative:
        # A deliberately wrong *fixture* in the host output only. A normal
        # source-level alias or a nonzero ASan exit alone is not a useful red.
        text=peers[-1].read_text();old='sm8750_bandwidth(SM8750_BANDWIDTH_STORAGE, 0, peak)'
        if text.count(old)!=1:fail('unexpected FC UFS call site for negative control')
        bad=d/'wrong-slot-fixture.cpp';bad.write_text(text.replace(old,old.replace('STORAGE','EXTERNAL')))
        link([*peers[:-1],bad],d/'wrong-slot-test')
        test=sp.run([d/'wrong-slot-test'],stdout=sp.PIPE,stderr=sp.STDOUT)
        (d/'wrong-slot-expected-rejection.log').write_bytes(test.stdout)
        if test.returncode!=1 or b'v.needOf(SM8750_BANDWIDTH_STORAGE)==Rate{0,votes?5836800u:0u}' not in test.stdout or b'==externalBefore' not in test.stdout or strictlog.DIAG.search(test.stdout):
            fail('wrong-slot control did not fail on the FC storage and external assertions')
        print('PASS actual FC UFS: 6 link/handle combinations; wrong-slot fixture rejected by both independent assertions')


def check(args,d):
    s,t=stage(args,d)
    report=args.report_dir.resolve() if args.report_dir else d/'logs'
    report.mkdir(parents=True,exist_ok=False)
    shutil.copyfile(d/'candidate.json',report/'candidate.json')
    def retain(src,name):
        # Persist the per-feature receipts even when the candidate's temporary
        # build directory is removed (including a failing independent lane).
        dest=report/name;dest.mkdir()
        for pattern in ('*.log','*.json'):
            for item in src.glob(pattern):shutil.copyfile(item,dest/item.name)
    h=d/'host'; h.mkdir(); (h/'IOKit').mkdir()
    (h/'IOKit/IOTypes.h').write_text('#include "GpuHost.h"\n')
    p=s/A/'platform/sm8750'
    flags=['-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
           '-DGPU_HOST_TEST','-isystem',h,'-I',t/'tests/kernel','-I',t/'kernel','-isystem',t,'-I',d/'y700_display',
           '-I',s/'drivers/common/include','-I',s/'drivers/common/rpmh',
           '-I',s/A,'-I',p,'-I',s/B,'-I',s/G/'tests']
    cc,cxx=os.environ.get('CC','cc'),os.environ.get('CXX','c++')
    extra=['-DY700_CHECK_SHADER_ABI','-I',d/'mesa/include'] if args.mesa else []
    run(cxx,'-std=c++23',*flags,*extra,HERE/'abi.cpp','-o',d/'abi')
    run(d/'abi')
    paired_votes(s,d,d,flags,cc,cxx)
    # The FC frame classifier and compositor fixture use the independently
    # pinned SurfacePixels and SoC GpuFrame, never copied 0.15 headers.
    run(cxx,'-std=c++20',*flags,'-I',s/G,HERE.parent/'test_frame.cpp','-o',d/'frames')
    run(d/'frames')
    import usb
    usb_out=d/'fc-usb-tests';usb_out.mkdir()
    try:usb.exercise(ROOT,s,d/'y700_dwc3',usb_out,cxx)
    finally:retain(usb_out,'fc-usb')
    import keyboard
    keyboard.exercise(HERE,d/'y700_k1',d,cc)
    run(cxx,'-std=c++17',*flags,HERE/'haptic-test.cpp','-o',d/'haptic-test')
    run(d/'haptic-test')
    run(os.environ.get('CLANGXX','clang++'),'-target','arm64e-apple-macos26','-std=c++17','-O2','-ffreestanding',
        '-fno-rtti','-fno-exceptions','-Wall','-Wextra','-Werror','-I',d/'y700_haptics','-c',
        HERE/'haptic-pair.cpp','-o',d/'haptic-pair.o')
    import metal4
    metal4.exercise(t,d,cxx)
    import power_candidate
    power_candidate.exercise(d/'fc_power',d/'fc-power-tests')
    import radio
    radio_out=d/'fc-radio-tests';radio_out.mkdir()
    try:radio.check(ROOT/'y700-macos',s,radio_out,cxx,d/'fc_bluetooth/y700-macos/drivers/soc/bluetooth')
    finally:retain(radio_out,'fc-radio')
    import audio_candidate
    audio_out=d/'fc-audio-tests';audio_out.mkdir()
    try:audio_candidate.exercise(d/'fc_audio/y700-macos/drivers/soc/audio',audio_out)
    finally:retain(audio_out,'fc-audio')
    import video_candidate
    video_out=d/'fc-video-tests';video_out.mkdir()
    try:video_candidate.exercise(d/'fc_video/y700-macos/drivers/soc/video',video_out)
    finally:retain(video_out,'fc-video')
    import camera_candidate
    camera_out=d/'fc-camera-tests';camera_out.mkdir()
    try:camera_candidate.exercise(d,camera_out)
    finally:retain(camera_out,'fc-camera')
    import touch_candidate
    touch_out=d/'fc-touch-tests';touch_out.mkdir()
    try:touch_candidate.exercise(d/'fc_touch/y700-macos/drivers/board/erhai/touch',touch_out,cxx)
    finally:retain(touch_out,'fc-touch')
    import pen_charger_candidate
    pen_charger_out=d/'fc-pen-charger-tests';pen_charger_out.mkdir()
    try:pen_charger_candidate.exercise(d/'fc_pen_charger/y700-macos/drivers/board/erhai/pen-charger',pen_charger_out)
    finally:retain(pen_charger_out,'fc-pen-charger')
    import sensor_candidate
    sensor_out=d/'fc-sensor-tests';sensor_out.mkdir()
    try:sensor_candidate.exercise(d/'fc_sensor/y700-macos/drivers/soc/sensors',sensor_out,cxx)
    finally:retain(sensor_out,'fc-sensor')
    import wifi_candidate
    wifi_out=d/'fc-wifi-tests'; wifi_out.mkdir()
    try: wifi_candidate.exercise(d/'fc_wifi/y700-macos/drivers/soc/wifi',wifi_out,cxx)
    finally: retain(wifi_out,'fc-wifi')
    import storage
    storage.exercise(d/'fc_ufs/y700-macos/drivers/soc/ufs',d,cxx)
    import board_input
    board_input.test(ROOT,d/'fc-buttons',cxx)
    import media
    for flavor,code in [('fc',ROOT/'y700-macos'),('oneplus',s)]:
        media.exercise(code/'drivers/soc/video',d/('video-'+flavor),HERE/'receipt.inc',cxx)
        run(cxx,'-std=c++17',*flags,'-I',code/'drivers/soc/audio/Sm8750Audio','-DV100_AUDIO='+str(int(flavor=='oneplus')),
            HERE/'audio-contract.cpp','-o',d/('audio-'+flavor))
        run(d/('audio-'+flavor))
    run('python3','-B',HERE/'test_bundle.py',args.turnipmetal)
    env=dict(os.environ,TURNIPMETAL_DIR=str(t),PYTHONDONTWRITEBYTECODE='1')
    def suite(root,name):
        recipe,=[x['run'] for x in tomllib.loads((root/'tests/host-tests.toml').read_text())['test'] if x['name']==name]
        out=d/('test-'+name); out.mkdir()
        print('RUN',name,flush=True)
        log=report/(name+'.log')
        results[name]=strictlog.execute(['bash','-eo','pipefail','-c',recipe],log,cwd=root,env=dict(env,OUT=str(out)),timeout=600)
        print(name,results[name],flush=True)
        (report/'suites.json').write_text(json.dumps(results,indent=2)+'\n')
    results={}
    for name in ('gpu-device','gpu-bandwidth-votes','gpu-sm8750-power','gpu-sm8750-rpmh','thermal-envelope-governor'):
        suite(s,name)
    for name in TOK:
        suite(t,name)
    failed=[name for name,x in results.items() if x['status']!='PASS']
    if failed: fail('host lanes failed: '+', '.join(failed)+' (use --report-dir NEW to retain every log)')


def main():
    ap=argparse.ArgumentParser(description=__doc__, epilog='Historical explicit --tm100 source selection in lab.py; fixed public source inputs are required. For the historical TM03 namespace, see lab.py --tm03 --help.')
    ap.add_argument('--system',type=Path,required=True)
    ap.add_argument('--turnipmetal',type=Path,required=True)
    ap.add_argument('--mesa',type=Path,help='exact locked Mesa for a real shader ABI compile')
    mode=ap.add_mutually_exclusive_group()
    mode.add_argument('--usb-out',type=Path,help='FC actual DWC3 pending-off and console ring gap model')
    mode.add_argument('--sensor-out',type=Path,help='FC sensor notification discovery, guarded original lifecycle and ALS/rotate path')
    mode.add_argument('--pen-charger-out',type=Path,help='actual FC pen charger suspend with init boost in flight')
    mode.add_argument('--touch-out',type=Path,help='actual FC touch/pen worker and original native IRQ/wake/stylus suites')
    mode.add_argument('--camera-out',type=Path,help='actual FC camera streaming/AE reuse and full original source tests')
    mode.add_argument('--audio-out',type=Path,help='actual FC speaker gain and six-amp reprobe regressions')
    mode.add_argument('--video-out',type=Path,help='actual FC VPU decoder frame recovery, spare RAW policy and all original VPU host tests')
    mode.add_argument('--wifi-out',type=Path,help='FC 26C91 AirLink, Wi-Fi datapath and TX ownership regression')
    mode.add_argument('--storage-out',type=Path,help='new full FC UFS sources and timeout/queue/lease regression')
    mode.add_argument('--fc-votes-out',type=Path,help='stage and test actual FC storage and upstream CPU/storage clients with the paired five-slot provider')
    mode.add_argument('--buttons-out',type=Path,help='corrected FC physical-button reference and actual exhaustive decode test')
    mode.add_argument('--display-out',type=Path,help='stage and test complete FC display source against new GPU contract')
    ap.add_argument('--legacy',type=Path,help='FC display source anchor v0.15.0')
    ap.add_argument('--elden',type=Path,help='fixed FC board table source')
    mode.add_argument('--driver-objects-out',type=Path,help='compile all fixed target metal Objective-C++ translation units with an authorized SDK')
    ap.add_argument('--sdk',type=Path,help='user-supplied authorized MacOSX26.1.sdk')
    ap.add_argument('--sdk-settings-sha256',help='independent SHA-256 of SDKSettings.json')
    ap.add_argument('--target-clang',help='Clang++ 21.1.8 path')
    mode.add_argument('--metal4-out',type=Path,help='new source tree and executable host tests for FC Metal4 policy')
    mode.add_argument('--radio-out',type=Path,help='new directory for staged FC radio source and targeted tests')
    mode.add_argument('--peripheral-objects-out',type=Path,help='compile exact FC public non-GPU freestanding leaf objects using builtin headers only')
    mode.add_argument('--objects-out',type=Path,help='new directory for real offline ARM64e GPU primitive objects and archive')
    mode.add_argument('--compiler-out',type=Path,help='new directory for the separately pinned AIR -> software Vulkan/lavapipe lab')
    ap.add_argument('--llvm',type=Path,help='LLVM 21.1.8 prefix with llvm-as, llvm-config, includes and static libraries')
    mode.add_argument('--backend-out',type=Path,help='new directory for the full pinned Mesa/Turnip host backend build and execution')
    mode.add_argument('--fc-source-root',type=Path,help='paired generic + complete FC display sealed root')
    ap.add_argument('--fc-source',type=Path,help='verified FC source root for driver objects')
    ap.add_argument('--fc-source-sha256',help='independently recorded source root SHA')
    ap.add_argument('--fc-commit',help='reviewed integration commit')
    mode.add_argument('--stage',type=Path,help='new source-only output directory instead of tests')
    ap.add_argument('--report-dir',type=Path,help='new directory to retain independent host suite logs/JSON')
    args=ap.parse_args()
    if (args.legacy or args.elden) and not (args.display_out or args.fc_source_root): ap.error('--legacy/--elden belong to --display-out or --fc-source-root')
    if (args.display_out or args.fc_source_root) and not (args.legacy and args.elden): ap.error('--display-out requires fixed --legacy and --elden')
    if any([args.sdk,args.sdk_settings_sha256,args.target_clang]) and not args.driver_objects_out: ap.error('SDK arguments belong to --driver-objects-out')
    if args.driver_objects_out and not all([args.sdk,args.sdk_settings_sha256,args.target_clang,args.fc_source,args.fc_source_sha256,args.fc_commit]):
        ap.error('--driver-objects-out needs authorized SDK, target Clang, and --fc-source/--fc-source-sha256/--fc-commit')
    if (args.fc_source or args.fc_source_sha256 or args.fc_commit) and not args.driver_objects_out:
        ap.error('FC source identity arguments belong to --driver-objects-out')
    if args.driver_objects_out and args.mesa: ap.error('driver objects consume Mesa headers from the verified FC root')
    if args.llvm and not args.compiler_out: ap.error('--llvm belongs to --compiler-out')
    if args.report_dir and (args.fc_source_root or args.fc_votes_out or args.stage or args.backend_out or args.compiler_out or args.objects_out or args.radio_out or args.metal4_out or args.driver_objects_out or args.display_out or args.buttons_out or args.storage_out or args.wifi_out or args.video_out or args.audio_out or args.peripheral_objects_out or args.camera_out or args.usb_out or args.touch_out or args.pen_charger_out or args.sensor_out): ap.error('--report-dir belongs to the paired host suite')
    if args.fc_source_root:
        import fc_source,display_candidate
        fc_source.export(args,ROOT,stage,display_candidate)
    elif args.stage:
        dest=args.stage.absolute()
        if dest.exists() or dest.is_symlink(): fail('stage destination already exists')
        dest.parent.mkdir(parents=True,exist_ok=True)
        # Keep invalid/unpaired trees private and do not leave anything that
        # a subsequent offline build could treat as a successful stage.
        with stage_inventory.temporary_stage(parent=dest.parent,prefix='.tm100-stage-') as tmp:
            tree=Path(tmp)/'source'; tree.mkdir()
            stage(args,tree)
            receipt, count = stage_inventory.seal(tree)
            if dest.exists() or dest.is_symlink(): fail('stage destination appeared during export')
            tree.rename(dest)
            print(f'FC source inventory: {count} regular files; receipt SHA-256 {receipt}')
    elif args.fc_votes_out:
        d=args.fc_votes_out.resolve();d.mkdir(parents=True,exist_ok=False)
        source=d/'candidate';source.mkdir();s,t=stage(args,source)
        h=d/'host';(h/'IOKit').mkdir(parents=True);(h/'IOKit/IOTypes.h').write_text('#include "GpuHost.h"\n')
        p=s/A/'platform/sm8750'
        flags=['-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
               '-DGPU_HOST_TEST','-isystem',h,'-I',t/'tests/kernel','-I',t/'kernel','-isystem',t,
               '-I',source/'y700_display','-I',s/'drivers/common/include','-I',s/'drivers/common/rpmh',
               '-I',s/A,'-I',p,'-I',s/B,'-I',s/G/'tests']
        paired_votes(s,source,d,flags,os.environ.get('CC','cc'),os.environ.get('CXX','c++'),negative=True)
    elif args.video_out:
        import video_candidate
        out=args.video_out.resolve();out.mkdir(parents=True,exist_ok=False)
        source=out/'candidate';source.mkdir()
        stage(args,source)
        video_candidate.exercise(source/'fc_video/y700-macos/drivers/soc/video',out)
    elif args.wifi_out:
        import wifi_candidate
        out=args.wifi_out.resolve();out.mkdir(parents=True,exist_ok=False)
        source=out/'candidate';source.mkdir()
        stage(args,source)
        wifi_candidate.exercise(source/'fc_wifi/y700-macos/drivers/soc/wifi',out,os.environ.get('CXX','c++'))
    elif args.storage_out:
        import storage
        out=args.storage_out.resolve();out.mkdir(parents=True,exist_ok=False)
        source=out/'candidate';source.mkdir()
        stage(args,source)
        storage.exercise(source/'fc_ufs/y700-macos/drivers/soc/ufs',out,os.environ.get('CXX','c++'))
    elif args.buttons_out:
        import board_input
        board_input.test(ROOT,args.buttons_out,os.environ.get('CXX','c++'))
    elif args.display_out:
        import display_candidate
        with stage_inventory.temporary_stage(prefix='y700-v100-display-') as tmp:
            s,t=stage(args,Path(tmp)); out=args.display_out.resolve()
            display_candidate.stage(s,t,args.system.resolve(),args.legacy.resolve(),args.elden.resolve(),out)
            display_candidate.exercise(out)
    elif args.driver_objects_out:
        import driver_objects
        import fc_source
        root=args.fc_source.resolve()
        binding=fc_source.verify(root,args.fc_source_sha256,args.fc_commit,require_mesa=True)
        t=root/'generic/turnipmetal'
        driver_objects.compile_all(t,root/'generic/mesa',args.sdk,args.sdk_settings_sha256,args.target_clang,
                                   args.driver_objects_out.resolve(),binding,
                                   lambda: fc_source.verify(root,args.fc_source_sha256,args.fc_commit,require_mesa=True))
    elif args.metal4_out:
        import metal4
        out=args.metal4_out.resolve()
        out.mkdir(parents=True,exist_ok=False)
        source=out/'candidate'; source.mkdir()
        _,t=stage(args,source)
        metal4.exercise(t,out,os.environ.get('CXX','c++'))
        print('PASS FC Metal4 shared range policy; target Objective-C++ driver needs the authorized SDK')
    elif args.usb_out:
        import usb
        out=args.usb_out.resolve();out.mkdir(parents=True,exist_ok=False)
        src=out/'candidate';src.mkdir();s,_=stage(args,src)
        usb.exercise(ROOT,s,src/'y700_dwc3',out,os.environ.get('CXX','c++'))
        print('PASS FC DWC3 source models; no physical USB/log access')
    elif args.sensor_out:
        import sensor_candidate
        out=args.sensor_out.resolve();out.mkdir(parents=True,exist_ok=False)
        src=out/'candidate';src.mkdir();stage(args,src)
        sensor_candidate.exercise(src/'fc_sensor/y700-macos/drivers/soc/sensors',out,os.environ.get('CXX','c++'))
        print('PASS FC sensor source models; actual sensor calibration and target driver pending')
    elif args.pen_charger_out:
        import pen_charger_candidate
        out=args.pen_charger_out.resolve();out.mkdir(parents=True,exist_ok=False)
        src=out/'candidate';src.mkdir();stage(args,src)
        pen_charger_candidate.exercise(src/'fc_pen_charger/y700-macos/drivers/board/erhai/pen-charger',out)
        print('PASS FC pen charger source model; real coil, GPIO and ADSP pending')
    elif args.touch_out:
        import touch_candidate
        out=args.touch_out.resolve();out.mkdir(parents=True,exist_ok=False)
        src=out/'candidate';src.mkdir();stage(args,src)
        touch_candidate.exercise(src/'fc_touch/y700-macos/drivers/board/erhai/touch',out,os.environ.get('CXX','c++'))
        print('PASS FC touch source models; actual panel, pen and target HID driver pending')
    elif args.camera_out:
        import camera_candidate
        out=args.camera_out.resolve();out.mkdir(parents=True,exist_ok=False)
        src=out/'candidate';src.mkdir();stage(args,src)
        camera_candidate.exercise(src,out)
        print('PASS FC camera source models; real sensors/ISP not certified')
    elif args.audio_out:
        import audio_candidate
        out=args.audio_out.resolve();out.mkdir(parents=True,exist_ok=False)
        src=out/'candidate';src.mkdir();stage(args,src)
        audio_candidate.exercise(src/'fc_audio/y700-macos/drivers/soc/audio',out)
        print('PASS FC audio; host models, no physical amplification')
    elif args.radio_out:
        import radio
        out=args.radio_out.resolve()
        out.mkdir(parents=True,exist_ok=False)
        source=out/'candidate';source.mkdir()
        s,_=stage(args,source)
        radio.check(ROOT/'y700-macos',s,out,os.environ.get('CXX','c++'),source/'fc_bluetooth/y700-macos/drivers/soc/bluetooth')
        print('PASS FC runtime H4 and retained Wi-Fi power selection; no physical radios')
    elif args.peripheral_objects_out:
        import peripheral_objects
        if git(args.system,'rev-parse','HEAD').decode().strip()!=PINS['system']['commit']:fail('wrong system pin')
        if git(args.turnipmetal,'rev-parse','HEAD').decode().strip()!=PINS['turnipmetal']['commit']:fail('wrong TurnipMetal pin')
        peripheral_objects.build(ROOT,args.system.resolve(),args.peripheral_objects_out.resolve())
    elif args.objects_out:
        import objects
        with stage_inventory.temporary_stage(prefix='y700-v100-objects-') as tmp:
            folder=Path(tmp)
            s,t=stage(args,folder)
            objects.build(s,t,args.objects_out.resolve(),json.loads((folder/'candidate.json').read_text()))
    elif args.compiler_out:
        if not args.mesa or not args.llvm: ap.error('--compiler-out needs --mesa and --llvm')
        llvm=args.llvm.resolve(); out=args.compiler_out.resolve()
        version=sp.check_output([llvm/'bin/llvm-config','--version'],text=True).strip()
        if version!='21.1.8' or not (llvm/'lib/libLLVMBitReader.a').is_file(): fail('LLVM 21.1.8 static toolchain required')
        if git(args.mesa,'rev-parse','HEAD').decode().strip()!=PINS['mesa']['commit']: fail('wrong Mesa checkout')
        out.mkdir(parents=True,exist_ok=False)
        with stage_inventory.temporary_stage(prefix='y700-v100-air-') as tmp:
            _,t=stage(args,Path(tmp)); lab=out/'lab'
            env=dict(os.environ,METAL_COMPILER_LAB=str(lab),LLVM_AS=str(llvm/'bin/llvm-as'),
                     LLVM=str(llvm),PATH=str(llvm/'bin')+os.pathsep+os.environ['PATH'],PYTHONDONTWRITEBYTECODE='1')
            # test_mesh launches eight-lane simdgroups. ARM hosts otherwise
            # default to four lanes in lavapipe, so one dispatch splits in two.
            # This setting is only for the software Vulkan test process.
            env.setdefault('LP_NATIVE_VECTOR_WIDTH', '256')
            result={}
            for part,argv in [('build',['python3','-B',t/'tests/compiler/build.py',args.mesa.resolve(),llvm,lab]),
                              ('air',['python3','-B','-m','unittest','discover','-v','-s','tests/compiler'])]:
                result[part]=strictlog.execute(argv,out/(part+'.log'),env=env,cwd=t)
                (out/'compiler-result.json').write_text(json.dumps(result,indent=2)+'\n')
                if result[part]['status']!='PASS': fail('AIR '+part+' failed, see compiler-result.json')
            summary = (out/'air.log').read_text().strip().splitlines()
            if not summary or summary[-1] != 'OK' or not any(row.startswith('Ran 194 tests in ') for row in summary):
                fail('incomplete AIR suite for the pinned compiler')
            print('AIR test LP_NATIVE_VECTOR_WIDTH=' + env['LP_NATIVE_VECTOR_WIDTH'])
        print('PASS AIR -> software Vulkan host lab; not an Apple Metal driver execution')
    elif args.backend_out:
        if not args.mesa: ap.error('--backend-out needs --mesa')
        if git(args.mesa,'rev-parse','HEAD').decode().strip()!=PINS['mesa']['commit']: fail('wrong Mesa checkout')
        out=args.backend_out.resolve()
        out.mkdir(parents=True,exist_ok=False)
        with stage_inventory.temporary_stage(prefix='y700-v100-backend-') as tmp:
            _,t=stage(args,Path(tmp))
            env=dict(os.environ,OUT=str(out),METAL_MESA_SOURCE=str(args.mesa.resolve()),PYTHONDONTWRITEBYTECODE='1')
            r=strictlog.execute(['python3','-B',t/'tests/backend/run.py'],out/'backend.log',env=env)
            (out/'backend-result.json').write_text(json.dumps(r,indent=2)+'\n')
            if r['status']!='PASS': fail('native backend failed exit/sanitizer gate; see backend-result.json and backend.log')
        print('PASS pinned native backend/host compiler, fake kernel; not the macOS bundle')
    else:
        with stage_inventory.temporary_stage(prefix='y700-v100-') as tmp: check(args,Path(tmp))
        print('PASS paired FC host candidate; backend, SDK/build and hardware NOT certified')
if __name__=='__main__': main()
