# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Offline FC GPU development gate. No device connection, activation, firmware or SDK downloads."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess as sp
import sys
import tomllib

HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[2]
S='f54fbf6c57a8a744725562eb211d82712d6c9869'
G='13d1782c909ceb9c2be45ab45d6e3fd8f5826193'
B=Path('drivers/soc/gpu/Sm8750Gpu/board')
A=B.parent/'adreno830'
PM=B.parent/'kits/AdrenoPM4'
BOARD=B/'Sm8750GpuBoard.cpp'
ENV={**os.environ,'GIT_ALLOW_PROTOCOL':'','GIT_NO_LAZY_FETCH':'1','GIT_NO_REPLACE_OBJECTS':'1','GIT_TERMINAL_PROMPT':'0'}
OLD='''  b->memory_mib = bootArg("sm8750-gpu-mem-cap-mib", 0);
  if (!b->memory_mib) b->memory_mib = sm8750_a830_memory_default(max_mem);
  b->render_reserve_mib = bootArg("sm8750-gpu-mem-ws-reserve-mib", 0);'''
NEW='''  const auto fcBudget = fc120gpu::choose(max_mem, sm8750_a830_memory_default(max_mem),
      bootArg("sm8750-gpu-mem-cap-mib", 0), bootArg("sm8750-gpu-mem-ws-reserve-mib", fc120gpu::WindowServerMiB));
  b->memory_mib = fcBudget.wiredMiB;
  b->render_reserve_mib = fcBudget.serverMiB;'''

def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()
def git(repo,*args):return sp.check_output(['git','-C',repo,*args],env=ENV)
def clean(repo,rev):
    if git(repo,'rev-parse','HEAD').decode().strip()!=rev or git(repo,'status','--porcelain','--untracked-files=all'):
        raise ValueError('require clean pinned Git input: '+str(repo))
def check_sources(repo,rev,paths):
    rows={}
    for rel in sorted(set(map(str,paths))):
        f=repo/rel
        if not f.is_file() or f.is_symlink():raise ValueError('missing or unsuitable source: '+rel)
        oracle=git(repo,'rev-parse',rev+':'+rel).strip()
        if git(repo,'hash-object','--no-filters',str(f)).strip()!=oracle:raise ValueError('working source differs: '+rel)
        rows[rel]={'blob':oracle.decode(),'sha256':sha(f)}
    return rows
def once(text,old,new):
    if text.count(old)!=1:raise ValueError('source preimage mismatch: '+old[:60])
    return text.replace(old,new)
def board_source(text):
    text=once(text,'#include "ErhaiGpuInputs.h"', '#include "FcVerifiedGpuInputs.h"  // not supplied by reference boards\n#include "FcGpuBudget.h"')
    block='  fillBoard(&board);\n  uint32_t smemId'
    text=once(text,block,'  fillBoard(&board);\n  if (!board.memory_mib) return kIOReturnBadArgument;\n  uint32_t smemId')
    return once(text,OLD,NEW)
def scope(p,lower,upper):return p[p.index(lower):p.index(upper,p.index(lower))].strip()+'\n'
def command(args,log):
    p=sp.run([str(a) for a in args],env=ENV,stdout=sp.PIPE,stderr=sp.STDOUT,timeout=120)
    with log.open('ab') as f:f.write(p.stdout)
    if p.returncode: raise RuntimeError(f'{args[0]} exited {p.returncode}: '+p.stdout.decode(errors='replace')[-3000:])
    return p.stdout.decode(errors='replace')

def exercise(s,g,out,clang=None,sdk=None,sdk_settings_sha256=None):
    s=s.resolve();g=g.resolve();out=out.resolve()
    if os.environ.get('GITHUB_ACTIONS')=='true':
        if 'detect_leaks=1' not in os.environ.get('ASAN_OPTIONS','').split(':') or any(
                'detect_leaks=0' in os.environ.get(k,'').split(':') for k in ('ASAN_OPTIONS','LSAN_OPTIONS')):
            raise ValueError('hosted GPU source gate requires leak checking; no silent weakening')
    if bool(sdk)!=bool(sdk_settings_sha256) or (sdk and not clang):
        raise ValueError('an authorized SDK also requires its independent SDKSettings digest and matching Clang')
    if out.exists() or any(out.is_relative_to(p) for p in (s,g,ROOT)):raise ValueError('fresh output outside all source repos required')
    clean(s,S);clean(g,G)
    lock=tomllib.loads((s/'pins/turnipmetal.lock.toml').read_text())
    if lock['source']['commit']!=G:raise ValueError('S120/G120 mismatch')
    # Status alone may omit a sparse/assume-unchanged file: bind all source
    # directories used for real outputs, including transitive interface headers.
    def by_tree(repo,pin,groups):
        return [x.decode() for x in git(repo,'ls-tree','-r','--name-only','-z',pin,'--',*groups).split(b'\0') if x]
    source_inputs={'system':by_tree(s,S,[str(A),str(PM),str(B),'pins/turnipmetal.lock.toml','pins/kernel-build.lock.toml']),
                   'graphics':by_tree(g,G,['kernel','gpu_abi.h','shader_abi.h','backend/kernel.cc','tests/kernel','tests/conformance/Gpu.h','tests/conformance/Case.h'])}
    # Only files actually read are required on sparse system checkouts; includes
    # from A/B/PM and G's core/host/test trees must match their Git tree.
    def check_pair():
        return {'system':check_sources(s,S,source_inputs['system']),'graphics':check_sources(g,G,source_inputs['graphics'])}
    sources=check_pair()
    out.mkdir(parents=True)
    outboard=out/'candidate/board';outboard.mkdir(parents=True)
    conformance=out/'candidate/tests/conformance/cases';conformance.mkdir(parents=True)
    src=(s/BOARD).read_text();generated=board_source(src)
    (outboard/BOARD.name).write_text(generated)
    shutil.copy2(HERE/'FcGpuBudget.h',outboard)
    for f in ['FcObserve.h','FcPresentedTrace.mm']:shutil.copy2(HERE/f,conformance)
    for p,label in ((ROOT,'fc'),(s,'system'),(g,'graphics')):
        licenses=out/'candidate/licenses'/label;licenses.mkdir(parents=True)
        for name in ('LICENSE','NOTICE'):shutil.copy2(p/name,licenses)
        if (p/'LICENSES').is_dir():shutil.copytree(p/'LICENSES',licenses/'LICENSES')
    host=out/'host';host.mkdir()
    for f in ['IOKit/IOTypes.h','IOKit/IOReturn.h','IOKit/IOLib.h','IOKit/IOBufferMemoryDescriptor.h','libkern/c++/OSObject.h']:
        dest=host/f;dest.parent.mkdir(parents=True,exist_ok=True);dest.write_text('#include "GpuHost.h"\n')
    prior=scope(src,'  b->memory_mib = bootArg','  b->qfprom_speedbin_offset')
    candidate=scope(generated,'  const auto fcBudget','  b->qfprom_speedbin_offset')
    (host/'prior.inc').write_text(prior);(host/'candidate.inc').write_text(candidate)
    (host/'info.inc').write_text(next(x for x in (g/'kernel/GpuDevice.h').read_text().splitlines() if 'void info(const GpuConnection' in x)+'\n')
    (host/'kept.inc').write_text(scope((g/'kernel/GpuResidency.cpp').read_text(),'uint64_t GpuDevice::keptLocked()', 'IOReturn GpuDevice::charge('))
    cc=os.environ.get('CC','cc');cxx=os.environ.get('CXX','c++')
    log=out/'compile.log'
    flags=['-Wall','-Wextra','-Werror','-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all','-fno-pie','-no-pie']
    # S120 budget header needs only IOReturn. Never use host includes for arm64e target compilation.
    basic=host/'basic/IOKit';basic.mkdir(parents=True);(basic/'IOTypes.h').write_text('using IOReturn = int;\n')
    command([cxx,'-std=c++20',*flags,'-pthread','-I',basic.parent,'-I',host,'-I',HERE,'-I',s/B,'-I',g,HERE/'host.cpp','-o',host/'policy'],log)
    output=command([host/'policy'],log)
    if 'budget source cases=160 ' not in output or 'presentation classifier cases=49' not in output:raise ValueError('incomplete real-source boundary run')
    connect=(g/'backend/kernel.cc').read_text()
    (host/'connect.inc').write_text(scope(connect,'bool connect(io_service_t accelerator)', 'const GpuInfo &info()'))
    (host/'call.inc').write_text(scope(connect,'kern_return_t call(GpuMethod method','}  // namespace kernel'))
    shader=(g/'shader_abi.h').read_text()
    (host/'shader_ids.inc').write_text(scope(shader,'constexpr uint32_t chipID','// What Metal'))
    # Compare against silicon glue constant, not merely a shared expected literal.
    command([cxx,'-std=c++20','-Wall','-Wextra','-Werror','-O1','-fsanitize=address,undefined',
        '-fno-sanitize-recover=all','-fno-pie','-no-pie','-I',host,'-I',g,'-I',s/A,HERE/'handshake.cpp','-o',host/'pair'],log)
    handshake=command([host/'pair'],log).strip()
    if '32 scripted IOKit outcomes, 1 compatible, 31 refused' not in handshake:raise ValueError('missing handshake cases')
    flags=['-std=c++23','-DGPU_HOST_TEST','-Wall','-Wextra','-Werror','-O1','-isystem',host,
           '-I',g/'tests/kernel','-I',g,'-I',g/'kernel','-I',g/'kernel/ArmSmmu4K',
           '-I',s/A,'-I',s/PM,'-I',s/'drivers/common/include','-I',s/'drivers/soc/gpu']
    units=[s/A/(f+'.cpp') for f in ('A830Rings','NativeAdrenoRing','NativeAdrenoSmmuContext')]+[g/'kernel'/(f+'.cpp') for f in ('GpuDevice','GpuResidency','GpuScheduler','GpuSpace')]
    obj=out/'host-objects';obj.mkdir()
    for f in units:command([cxx,*flags,'-c',f,'-o',obj/(f.stem+'.o')],log)
    san=['-fsanitize=address,undefined','-fno-sanitize-recover=all','-fno-pie']
    command([cc,'-std=c11',*san,'-O1','-Wall','-Wextra','-Werror','-c',s/PM/'AdrenoPM4.c','-o',host/'pm4.o'],log)
    command([cxx,*flags,*san,'-no-pie',HERE/'ring.cpp',s/A/'NativeAdrenoRing.cpp',host/'pm4.o','-o',host/'rings'],log)
    ring_test=command([host/'rings'],log).strip()
    if '18 traces' not in ring_test or 'no register IO' not in ring_test:raise ValueError('incomplete physical-driver host regression')
    command([cc,'-std=c11','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
        '-fno-pie','-no-pie','-I',g/'kernel/ArmSmmu4K',g/'tests/kernel/paged-boundaries.c',g/'kernel/ArmSmmu4K/ArmSmmu4KPaged.c',
        '-o',host/'paged'],log)
    command([host/'paged'],log)
    leaves={}
    if clang:
        tool=command([clang,'--version'],log).splitlines()[0]
        if not re.search(r'clang version 21\.1\.8\b',tool):raise ValueError('cross-objects require pinned Clang 21.1.8')
        cross=out/'arm64e-objects';cross.mkdir()
        sys.path.insert(0,str(HERE.parent.parent/'v100'));from target_object import inspect_target
        leaf_sources=[HERE/'AbiLeaf.cpp',s/PM/'AdrenoPM4.c',*sorted((g/'kernel/ArmSmmu4K').glob('*.c'))]
        if len(leaf_sources)!=5:raise ValueError('unexpected target leaves')
        for f in leaf_sources:
            target=cross/(f.stem+'.o')
            command([clang,'-target','arm64e-apple-macos26.0','-std='+('c++20' if f.suffix=='.cpp' else 'c11'),
                '-ffreestanding','-fno-builtin','-fno-common','-fno-exceptions','-mkernel','-ffixed-x18',
                '-mno-red-zone','-mgeneral-regs-only','-O2','-Wall','-Wextra','-Werror','-I',g,'-I',HERE,
                '-c',f,'-o',target],log)
            leaves[target.name]={'source_sha256':sha(f),'object_sha256':sha(target),'format':inspect_target(target),'bytes':target.stat().st_size}
    probe_object=None
    if sdk:
        sdk=Path(sdk).resolve(strict=True)
        from driver_objects import preflight, sdk_tree_sha
        spec=tomllib.loads((s/'pins/kernel-build.lock.toml').read_text())['mac_sdk']
        if sdk_settings_sha256!=spec['settings_sha256']:raise ValueError('wrong independent SDKSettings fingerprint')
        preflight(sdk,sdk_settings_sha256)
        sdk_tree=sdk_tree_sha(sdk)
        flags=['-target','arm64e-apple-macos26.0','-isysroot',sdk,'-std=c++20','-O2','-Wall','-Wextra','-Werror','-fobjc-arc']
        objfile=out/'FcPresentedTrace.o'
        command([clang,*flags,'-I',g/'tests/conformance/cases','-I',conformance,'-MD','-MF',out/'probe.d',
                 '-c',conformance/'FcPresentedTrace.mm','-o',objfile],log)
        preflight(sdk,sdk_settings_sha256)
        if sdk_tree_sha(sdk)!=sdk_tree:raise ValueError('SDK contents changed during observation build')
        probe_object={'sha256':sha(objfile),'sdk_tree_sha256':sdk_tree,'format':inspect_target(objfile),'sdk_settings_sha256':sdk_settings_sha256,
                      'note':'observation TU compiled; not linked, run or shown on hardware'}
    boardRef=ROOT/'y700-macos/drivers/soc/gpu/erhai/ErhaiGpuInputs.h'
    refuse=0
    for mode in ('missing-preimage','double-preimage','wrong-board-include'):
        corrupt={'missing-preimage':src.replace(OLD,''),'double-preimage':src+OLD,'wrong-board-include':src.replace('ErhaiGpuInputs','OtherGpuInputs')}[mode]
        try:board_source(corrupt)
        except ValueError:refuse+=1
        else:raise ValueError('invalid source accepted: '+mode)
    clean(s,S);clean(g,G)
    if check_pair()!=sources:raise ValueError('one or more public inputs changed during build')
    source_ledger=out/'source-files.json';source_ledger.write_text(json.dumps(sources,sort_keys=True,indent=2)+'\n')
    receipt={'source_ledger_sha256':sha(source_ledger),'source_units_bound':{k:len(v) for k,v in sources.items()},'system':S,'graphics':G,'local_source_commit':git(ROOT,'rev-parse','HEAD').decode().strip(),
        'local_tracked_source_clean':not bool(git(ROOT,'status','--porcelain','--untracked-files=all')),
        'status':'HOST_SOURCE_PASS','registered_defaults_changed':False,'target_activation':'BLOCKED',
        'reserve_mib':1536,'host_budget_and_observer':output.strip().splitlines(),'strict_overlay_rejections':refuse,'backend_handshake':handshake,'actual_ring_on_host':ring_test,'observation_object':probe_object,
        'host_a830_g120_translation_units':{f.name:sha(obj/(f.stem+'.o')) for f in units},'portable_page_table_regression':'PASS',
        'sanitizer_env':{name:os.getenv(name,'(runtime default)') for name in ('ASAN_OPTIONS','UBSAN_OPTIONS')},
        'arm64e_unlinked_only':leaves,'source_pair':{str(p.relative_to(g)):sha(p) for p in
        [g/'gpu_abi.h',g/'shader_abi.h',g/'backend/kernel.cc',g/'kernel/GpuUserClient.cpp',g/'kernel/GpuResidency.cpp',g/'kernel/GpuHardware.h']},
        'reference_board_header_sha256_not_fc_qualification':sha(boardRef),
        'generated_files':{str(p.relative_to(out)):sha(p) for p in sorted((out/'candidate').rglob('*')) if p.is_file()},
        'blocked':['matched, independently verified TB322FC board GPU input table and authorized firmware',
            'Apple target framework/SDK/KDK compilation, linking and approved deployment','FC actual Adreno rings, physical panel/DP scanout and presented callbacks']}
    (out/'receipt.json').write_text(json.dumps(receipt,indent=2,sort_keys=True)+'\n')
    print(output,end='');print(handshake);print(ring_test);print(f'{len(units)} A830/G120 host objects; {len(leaves)} unlinked arm64e objects; FC physical GPU BLOCKED')
    return receipt
if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--system',type=Path,required=True);p.add_argument('--graphics',type=Path,required=True)
    p.add_argument('--out',required=True,type=Path);p.add_argument('--clang',help='optional exact Clang 21.1.8 for arm64e leaves')
    p.add_argument('--sdk',type=Path,help='optional authorized MacOSX26.1.sdk for the observation translation unit only')
    p.add_argument('--sdk-settings-sha256',help='required independent fingerprint for --sdk')
    p.add_argument('--require-target',action='store_true',help='unavailable: do not stage, deploy or connect')
    a=p.parse_args()
    if a.require_target:
        print('BLOCKED: verified FC board calibration/firmware, Apple target chain and physical GPU evidence unavailable',file=sys.stderr);sys.exit(3)
    exercise(a.system,a.graphics,a.out,a.clang,a.sdk,a.sdk_settings_sha256)
