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
import tempfile
import tomllib

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
PINS = tomllib.loads((HERE / 'inputs.toml').read_text())
G = Path('drivers/soc/gpu')
A = G / 'Sm8750Gpu/adreno830'
B = Path('drivers/board/erhai/gpu')
SYSTEM = ('LICENSE', 'LICENSES', 'NOTICE', 'pins/turnipmetal.lock.toml', 'tests/host-tests.toml',
          'tools/build-support/turnipmetal.py', str(G), 'drivers/common/include',
          'drivers/common/rpmh', 'drivers/soc/thermal', 'drivers/soc/ufs', 'drivers/soc/usb/Sm8750Dwc3/Sm8750Dwc3.cpp','drivers/soc/usb/Sm8750Dwc3/tests/usb_sleep_ask_host.cpp', str(B))
TOK = ('kernel','page-tables','hazards','retirement','notifications','pipeline-variants','conformance','build-trees')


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
    # These are source headers (including only names/lengths/digests), not FW.
    # Mesa otherwise discovers the host's optional SPIRV-Tools library and
    # leaves disassembler symbols in libturnip.a. Upstream's explicit final
    # link does not link that optional library. This does not disable SPIR-V.
    backend=t/'tools/metal_backend.py'
    needle="'display-info=disabled xlib-lease=disabled default_library=static'"
    text=backend.read_text()
    if text.count(needle)!=1: fail('unexpected Mesa build recipe')
    backend.write_text(text.replace(needle,"'spirv-tools=disabled display-info=disabled xlib-lease=disabled default_library=static'"))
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
    # Preserve third-party provenance even in isolated source directories.
    notices=folder/'provenance'; notices.mkdir()
    for n in ('LICENSE','NOTICE'):
        shutil.copyfile(ROOT/n,notices/n)
    shutil.copytree(ROOT/'LICENSES',notices/'Y700-LICENSES')
    (folder/'y700_dwc3/LICENSE').write_bytes(git(ROOT,'show',usb.HEAD+':y700-macos/drivers/soc/usb/Sm8750Dwc3/LICENSE'))
    if args.mesa: extract(args.mesa,'mesa',folder/'mesa',('include','docs/license.rst'))
    (folder/'candidate.json').write_text(json.dumps({
        'status':'source-only; not bootable or device validated',
        'inputs':PINS,'gpu_abi_sha256':digest(t/'gpu_abi.h'),
        'shader_abi_sha256':digest(t/'shader_abi.h'),
        'mesa_recipe_sha256':digest(backend),'board_glue_sha256':digest(glue),'five_slot_header_sha256':digest(vote_header),
        'fc_k1_sha256':digest(key_unit),'fc_usb_sleep_sha256':digest(usb_unit),'display_adapter_sha256':digest(display/'v100/SplitScanout.h')},indent=2)+'\n')
    return s,t


def check(args,d):
    s,t=stage(args,d)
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
    run(cc,'-std=c11',*flags,'-c',p/'Sm8750Rpmh.c','-o',d/'rpmh.o')
    import vote_clients
    peers=vote_clients.make(s,d)
    vote_clients.guard(cxx,s,d)
    run(cxx,'-std=c++23',*flags,'-pthread','-I',s/'drivers/soc/thermal',*peers,HERE/'board-test.cpp',HERE/'provider-test.cpp',
        p/'Sm8750BandwidthVotes.cpp',d/'rpmh.o','-o',d/'votes')
    run(d/'votes')
    # The FC frame classifier and compositor fixture use the independently
    # pinned SurfacePixels and SoC GpuFrame, never copied 0.15 headers.
    run(cxx,'-std=c++20',*flags,'-I',s/G,HERE.parent/'test_frame.cpp','-o',d/'frames')
    run(d/'frames')
    import usb
    usb.exercise(ROOT,s,d/'y700_dwc3',d,cxx)
    import keyboard
    keyboard.exercise(HERE,d/'y700_k1',d,cc)
    run('python3','-B',HERE/'test_bundle.py',args.turnipmetal)
    env=dict(os.environ,TURNIPMETAL_DIR=str(t),PYTHONDONTWRITEBYTECODE='1')
    def suite(root,name):
        recipe,=[x['run'] for x in tomllib.loads((root/'tests/host-tests.toml').read_text())['test'] if x['name']==name]
        out=d/('test-'+name); out.mkdir()
        print('RUN',name,flush=True)
        run('bash','-eo','pipefail','-c',recipe,cwd=root,env=dict(env,OUT=str(out)))
    for name in ('gpu-device','gpu-bandwidth-votes','gpu-sm8750-power','gpu-sm8750-rpmh','thermal-envelope-governor'):
        suite(s,name)
    for name in TOK:
        suite(t,name)


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--system',type=Path,required=True)
    ap.add_argument('--turnipmetal',type=Path,required=True)
    ap.add_argument('--mesa',type=Path,help='exact locked Mesa for a real shader ABI compile')
    mode=ap.add_mutually_exclusive_group()
    mode.add_argument('--backend-out',type=Path,help='new directory for the full pinned Mesa/Turnip host backend build and execution')
    mode.add_argument('--stage',type=Path,help='new source-only output directory instead of tests')
    args=ap.parse_args()
    if args.stage:
        dest=args.stage.absolute()
        if dest.exists() or dest.is_symlink(): fail('stage destination already exists')
        dest.parent.mkdir(parents=True,exist_ok=True)
        # Keep invalid/unpaired trees private and do not leave anything that
        # a subsequent offline build could treat as a successful stage.
        with tempfile.TemporaryDirectory(dir=dest.parent,prefix='.tm100-stage-') as tmp:
            tree=Path(tmp)/'source'; tree.mkdir()
            stage(args,tree)
            if dest.exists() or dest.is_symlink(): fail('stage destination appeared during export')
            tree.rename(dest)
    elif args.backend_out:
        if not args.mesa: ap.error('--backend-out needs --mesa')
        if git(args.mesa,'rev-parse','HEAD').decode().strip()!=PINS['mesa']['commit']: fail('wrong Mesa checkout')
        out=args.backend_out.resolve()
        out.mkdir(parents=True,exist_ok=False)
        with tempfile.TemporaryDirectory(prefix='y700-v100-backend-') as tmp:
            _,t=stage(args,Path(tmp))
            env=dict(os.environ,OUT=str(out),METAL_MESA_SOURCE=str(args.mesa.resolve()),PYTHONDONTWRITEBYTECODE='1')
            run('python3','-B',t/'tests/backend/run.py',env=env,timeout=7200)
        print('PASS pinned native backend/host compiler, fake kernel; not the macOS bundle')
    else:
        with tempfile.TemporaryDirectory(prefix='y700-v100-') as tmp: check(args,Path(tmp))
        print('PASS paired FC host candidate; backend, SDK/build and hardware NOT certified')
if __name__=='__main__': main()
