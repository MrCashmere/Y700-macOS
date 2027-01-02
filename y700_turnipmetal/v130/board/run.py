# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Actual S130/G130 source budget, presentation classifier and native ring host gate."""
import argparse, hashlib, importlib.util, json, os, subprocess as sp, shutil, sys, tomllib
from pathlib import Path
HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[2]
LEGACY=HERE.parents[1]/'v120'/'gpu_target'
spec=importlib.util.spec_from_file_location('fc120_budget_gate',LEGACY/'run.py')
prior=importlib.util.module_from_spec(spec);spec.loader.exec_module(prior)
S='58fbb28c3de8e10b79753f79461ecf30169f9f17'
G='59a4371f7d77ec0a1c6a22aea0a7f6aa04f89cd7'
def exercise(s,g,out,clang=None):
    s,g,out=s.resolve(),g.resolve(),out.resolve()
    if out.exists() or any(out.is_relative_to(p) for p in (ROOT,s,g)):
        raise ValueError('fresh external output required')
    if os.getenv('GITHUB_ACTIONS')=='true':
        if 'detect_leaks=1' not in os.getenv('ASAN_OPTIONS','').split(':') or any(
            'detect_leaks=0' in os.getenv(k,'').split(':') for k in ('ASAN_OPTIONS','LSAN_OPTIONS')):
            raise ValueError('CI must exercise leak detection')
    prior.clean(s,S);prior.clean(g,G)
    for name in ('ASAN_OPTIONS','UBSAN_OPTIONS'):
        prior.ENV[name]=':'.join(v for v in (os.getenv(name,''),'halt_on_error=1') if v)
    if tomllib.loads((s/'pins/turnipmetal.lock.toml').read_text())['source']['commit']!=G:
        raise ValueError('S130/G130 mismatch')
    def bound(repo,commit,paths):
        files=[x.decode() for x in prior.git(repo,'ls-tree','-r','--name-only','-z',commit,'--',*map(str,paths)).split(b'\0') if x]
        return prior.check_sources(repo,commit,files)
    sgroups=[prior.B,prior.A,prior.PM,'drivers/common/include','pins/turnipmetal.lock.toml']
    ggroups=['gpu_abi.h','kernel/GpuDevice.h','kernel/GpuResidency.cpp','kernel/ArmSmmu4K','tests/kernel']
    sources={'system':bound(s,S,sgroups),'graphics':bound(g,G,ggroups)}
    out.mkdir(); board=out/'candidate/board';host=out/'host';board.mkdir(parents=True);host.mkdir()
    src=(s/prior.BOARD).read_text();generated=prior.board_source(src)
    (board/prior.BOARD.name).write_text(generated)
    shutil.copyfile(LEGACY/'FcGpuBudget.h',board/'FcGpuBudget.h')
    # Extract actual version-paired source bodies. The original FC budget
    # test is preserved; only the source implementation behind it changes.
    snippets={
        'prior.inc':prior.scope(src,'  b->memory_mib = bootArg','  b->qfprom_speedbin_offset'),
        'candidate.inc':prior.scope(generated,'  const auto fcBudget','  b->qfprom_speedbin_offset'),
        'info.inc':next(x for x in (g/'kernel/GpuDevice.h').read_text().splitlines() if 'void info(const GpuConnection' in x)+'\n',
        'kept.inc':prior.scope((g/'kernel/GpuResidency.cpp').read_text(),'uint64_t GpuDevice::keptLocked()', 'IOReturn GpuDevice::charge('),
    }
    for name,text in snippets.items():(host/name).write_text(text)
    basic=host/'basic/IOKit';basic.mkdir(parents=True);(basic/'IOTypes.h').write_text('using IOReturn = int;\n')
    # Force ABI3, independent of what the inherited classifier knows.
    abi=host/'abi3.h';abi.write_text('#include "gpu_abi.h"\nstatic_assert(GpuAbiVersion==3 && GpuOpenType==0x41330003);\n')
    cxx=os.getenv('CXX','c++');cc=os.getenv('CC','cc')
    log=out/'compile.log';flags=['-Wall','-Wextra','-Werror','-O1','-fsanitize=address,undefined','-fno-sanitize-recover=all','-fno-pie','-no-pie']
    outputs={}
    prior.command([cxx,'-std=c++20',*flags,'-pthread','-I',basic.parent,'-I',host,'-I',LEGACY,'-I',s/prior.B,'-I',g,
        '-include',abi,LEGACY/'host.cpp','-o',host/'policy'],log)
    outputs['budget_observer']=prior.command([host/'policy'],log).strip()
    if 'budget source cases=160 ' not in outputs['budget_observer'] or 'presentation classifier cases=49' not in outputs['budget_observer']:
        raise ValueError('incomplete budget and presentation boundary replay')
    # Actual S130 firmware command *encoding* and ring lifecycle with the
    # original mock IOKit type headers and in-process arrays: no register I/O.
    for rel in ('IOKit/IOTypes.h','IOKit/IOReturn.h','IOKit/IOLib.h','IOKit/IOBufferMemoryDescriptor.h','libkern/c++/OSObject.h'):
        f=host/rel;f.parent.mkdir(parents=True,exist_ok=True);f.write_text('#include "GpuHost.h"\n')
    prior.command([cc,'-std=c11',*flags,'-c',s/prior.PM/'AdrenoPM4.c','-o',host/'pm4.o'],log)
    prior.command([cxx,'-std=c++23','-DGPU_HOST_TEST',*flags,'-isystem',host,'-I',g/'tests/kernel','-I',g,'-I',g/'kernel',
        '-I',s/prior.A,'-I',s/prior.PM,'-I',s/'drivers/common/include','-I',s/'drivers/soc/gpu',
        LEGACY/'ring.cpp',s/prior.A/'NativeAdrenoRing.cpp',host/'pm4.o','-o',host/'rings'],log)
    outputs['ring']=prior.command([host/'rings'],log).strip()
    if '18 traces' not in outputs['ring'] or 'no register IO' not in outputs['ring']:
        raise ValueError('incomplete S130 native ring replay')
    leaves={}
    if clang:
        version=prior.command([clang,'--version'],log).splitlines()[0]
        if 'clang version 21.1.8' not in version:
            raise ValueError('cross objects require pinned Clang21.1.8')
        sys.path.insert(0,str(HERE.parents[1]/'v100'))
        from target_object import inspect_target
        cross=out/'arm64e-objects';cross.mkdir()
        leaf_sources=[HERE/'AbiLeaf.cpp',s/prior.PM/'AdrenoPM4.c',*sorted((g/'kernel/ArmSmmu4K').glob('*.c'))]
        if len(leaf_sources)!=5:raise ValueError('unexpected target leaves')
        for f in leaf_sources:
            target=cross/(f.stem+'.o')
            prior.command([clang,'-target','arm64e-apple-macos26.0','-std='+('c++20' if f.suffix=='.cpp' else 'c11'),
                '-ffreestanding','-fno-builtin','-fno-common','-fno-exceptions','-mkernel','-ffixed-x18',
                '-mno-red-zone','-mgeneral-regs-only','-O2','-Wall','-Wextra','-Werror','-I',g,'-I',LEGACY,
                '-c',f,'-o',target],log)
            leaves[target.name]={'source_sha256':prior.sha(f),'object_sha256':prior.sha(target),'format':inspect_target(target),'bytes':target.stat().st_size}
    prior.clean(s,S);prior.clean(g,G)
    if sources!={'system':bound(s,S,sgroups),'graphics':bound(g,G,ggroups)}:
        raise ValueError('pinned input changed during run')
    sl=out/'source-files.json';sl.write_text(json.dumps(sources,indent=2,sort_keys=True)+'\n')
    r={'system':S,'graphics':G,'abi':3,'status':'HOST_SOURCE_PASS','reserve_mib':1536,'budget_cases':160,'classifier_cases':49,'ring_cases':18,
       'outputs':outputs,'source_ledger_sha256':prior.sha(sl),'source_units_bound':{k:len(v) for k,v in sources.items()},
       'local_source_commit':prior.git(ROOT,'rev-parse','HEAD').decode().strip(),
       'source_sha256':{str(p.relative_to(ROOT)):prior.sha(p) for p in (Path(__file__),LEGACY/'run.py',LEGACY/'host.cpp',LEGACY/'ring.cpp',LEGACY/'FcGpuBudget.h',LEGACY/'FcObserve.h')},
       'generated_board_sha256':prior.sha(board/prior.BOARD.name),
       'snippet_sha256':{name:prior.sha(host/name) for name in snippets},
       'test_binary_sha256':{n:prior.sha(host/n) for n in ('policy','rings','pm4.o')},
       'arm64e_unlinked_only':leaves,
       'cxx':prior.command([cxx,'--version'],log).splitlines()[0],
       'sanitizers':{k:prior.ENV[k] for k in ('ASAN_OPTIONS','UBSAN_OPTIONS')},
       'scope':'Host-only classifier, budget and simulated ring; no device access. These 227 cases are supplementary, not new 2000 rounds.',
       'target':'BLOCKED: no FC verified board input/authorized firmware and Apple target SDK/KDK; no complete target driver/link or deployment'}
    (out/'receipt.json').write_text(json.dumps(r,sort_keys=True,indent=2)+'\n')
    print(json.dumps(r))
    return r
if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    for n in ('system','graphics','out'):p.add_argument('--'+n,type=Path,required=True)
    p.add_argument('--clang',help='optional exact LLVM21.1.8 clang for five freestanding unlinked Mach-O objects')
    a=p.parse_args();exercise(a.system,a.graphics,a.out,a.clang)
