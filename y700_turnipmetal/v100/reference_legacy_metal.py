# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Linux x86_64 exact FC legacy translator replay. Default has no online fetch.

Explicit --prepare-cache obtains only the locked public registry inputs.
Otherwise a dedicated prefilled --cargo-home and the pinned CPU ICD are mandatory.
All test output is in a fresh directory; this is not TM1 driver/device evidence.
"""
import argparse
import hashlib
import json
import os
import shutil
from pathlib import Path
import re
import subprocess as sp
import tarfile
import tomllib
import strictlog

ROOT=Path(__file__).resolve().parents[2]
PIN='46e7cc96a284150bdf19b4a6a7890b0a8bc0ef71'
FC='7fd1e81b41c9795f7cb82776fdac843db0c66813'
NIGHTLY='nightly-2026-09-05'
RUST='rustc 1.100.0-nightly (0ed41eb41 2026-09-04)'
LOCK='fa01689836917662082669042077c32c4fc46f2d57d04593fd13794005cc095e'
ICD='9a6a0d616f3f2efc2d227f89653047e5330ff634b0519ffbf1b2c60dc1c0e0e7'
ICD_LIB='0004262f4dc95585492d55925face67a79a7c869ad8760b42ae01bd0bdb807a2'
TOOL_HASHES={'bin/rustc':'886720b1dcdfd45e9113265b4e884c9b2ca421b98d54582a2bad9bca387c955e',
             'bin/cargo':'191f2281b92a06b259a1c74325b486fa081a9ce4fbc4d982c1326a3a5ede2268',
             'lib/rustlib/x86_64-unknown-linux-gnu/bin/llvm-as':'57bdd9fdeea7f009c06423e06e50ebd47e25f2b8d8b42957e5067753672eda99'}
UNHELD={
'tests::unheld_colors::held_colors_stay_in_every_render_pass',
'tests::unheld_colors::an_unused_unheld_color_is_in_no_render_pass',
'tests::unheld_colors::a_fetch_of_an_unheld_color_reads_zero_in_an_instance_that_holds_it',
'tests::unheld_colors::writes_of_an_unheld_color_start_from_zero',
'tests::unheld_colors::a_blend_into_an_unheld_color_blends_over_zero'}
COMPAT={
'tests::format_2_2_libraries::a_format_2_2_library_compiles_as_today_s_layout',
'tests::engine_struct_array_reference::each_thread_reaches_its_own_element',
'tests::engine_fragment::a_group_on_a_color_input_takes_the_fetch_s_order',
'tests::engine_slot_argument_samplers::the_binder_writes_the_slot_and_the_argument_samplers',
'tests::engine_slot_argument_samplers::a_slot_texture_samples_through_an_argument_buffer_sampler',
'container::tests::format_2_2_entries_hold_their_module_to_the_next_start',
'abi::tests::a_reference_to_an_array_of_structs_states_its_element'}


def digest(path):
    h=hashlib.sha256()
    with path.open('rb') as f:
        for block in iter(lambda:f.read(1<<20),b''):h.update(block)
    return h.hexdigest()


def cache_identity(home,lock):
    if not home.is_dir() or not (home/'registry/cache').is_dir():
        raise ValueError('missing prefilled CARGO_HOME registry cache; run explicit --prepare-cache first')
    if any((home/x).exists() for x in ['config','config.toml']):
        raise ValueError('dedicated CARGO_HOME must not contain source replacement or executable config')
    packages=tomllib.loads(lock.read_text())['package']
    hashes={x['name']+'-'+x['version']+'.crate':x['checksum'] for x in packages if x.get('checksum')}
    seen={}
    for entry in (home/'registry/cache').glob('*/*.crate'):
        if entry.is_symlink() or entry.name not in hashes or entry.name in seen or digest(entry)!=hashes[entry.name]:
            raise ValueError('unexpected, duplicate or checksum-mismatched registry archive: '+entry.name)
        seen[entry.name]=hashes[entry.name]
    # Quickly reject empty/incorrect cache before extracting the large source.
    # Cargo's subsequent offline metadata and test build check target closure.
    for required in ('ash-0.38.0+1.3.281.crate','serde-1.0.230.crate','sha2-0.11.3.crate'):
        if required not in seen:raise ValueError('missing exact required registry archive: '+required)
    return seen


def validate_tests(path,result,expected,counts):
    s=path.read_text(errors='replace')
    names=re.findall(r'^test (.+) \.\.\. (\w+)$',s,re.M)
    summaries=re.findall(r'^test result: ok\. ([1-9][0-9]*) passed; 0 failed; 0 ignored; 0 measured;',s,re.M)
    passed=[name for name,status in names if status=='ok']
    result.update(tests_passed=list(map(int,summaries)),cases=passed,log_sha256=digest(path))
    if len(names)!=len(expected) or len(set(passed))!=len(expected) or set(passed)!=expected or sorted(result['tests_passed'])!=sorted(counts):
        result['status']='FAIL'
    return result


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--translator',type=Path,required=True)
    p.add_argument('--cargo-home',type=Path,required=True,help='dedicated public dependency cache, no user config')
    p.add_argument('--icd',type=Path,help='fixed original Debian lavapipe JSON (mandatory for replay)')
    p.add_argument('--icd-library',type=Path,help='exact libvulkan_lvp.so used by replay')
    p.add_argument('--out',type=Path,required=True)
    p.add_argument('--cargo-lock',type=Path,default=Path(__file__).parent/'coverage/legacy-Cargo.lock')
    p.add_argument('--jobs',type=int,default=1,choices=range(1,9))
    p.add_argument('--lane',choices=['unheld-colors','library-compat'],help='retry one independent failed lane; never marks both passed')
    mode=p.add_mutually_exclusive_group()
    mode.add_argument('--prepare-cache',action='store_true',help='explicit online acquisition of locked public inputs only; no tests')
    mode.add_argument('--cache-only',action='store_true',help='verify offline cache and metadata only; no tests')
    a=p.parse_args()
    if a.lane and (a.prepare_cache or a.cache_only):p.error('--lane belongs to offline testing')
    t=a.translator.resolve();out=a.out.resolve();home=a.cargo_home.resolve();lock=a.cargo_lock.resolve()
    if not lock.is_file() or digest(lock)!=LOCK:raise ValueError('missing or different exact legacy Cargo.lock')
    if sp.check_output(['git','--no-replace-objects','-C',t,'rev-parse','HEAD'],text=True).strip()!=PIN:raise ValueError('wrong FC translator pin')
    if not a.prepare_cache:
        seen=cache_identity(home,lock)
        if not a.icd or not a.icd_library:raise ValueError('provide fixed CPU ICD and library')
        icd=a.icd.resolve();lib=a.icd_library.resolve()
        if not icd.is_file() or digest(icd)!=ICD or not lib.is_file() or digest(lib)!=ICD_LIB:
            raise ValueError('wrong CPU ICD JSON or library identity')
    else:
        home.mkdir(parents=True,exist_ok=True)
        if any((home/x).exists() for x in ['config','config.toml']):raise ValueError('dedicated CARGO_HOME must not contain config')
    version=sp.check_output(['rustup','run',NIGHTLY,'rustc','--version'],text=True).strip()
    sysroot=Path(sp.check_output(['rustup','run',NIGHTLY,'rustc','--print','sysroot'],text=True).strip())
    if version!=RUST or any(not (sysroot/x).is_file() or digest(sysroot/x)!=h for x,h in TOOL_HASHES.items()):
        raise ValueError('wrong exact Linux x86_64 nightly tools')
    llvm=sysroot/'lib/rustlib/x86_64-unknown-linux-gnu/bin'
    out.mkdir(parents=True,exist_ok=False);src=out/'src';src.mkdir()
    proc=sp.Popen(['git','--no-replace-objects','-C',t,'archive',PIN],stdout=sp.PIPE)
    with tarfile.open(fileobj=proc.stdout,mode='r|') as arc:arc.extractall(src,filter='data')
    if proc.wait():raise RuntimeError('git archive failed')
    patches=ROOT/'y700-macos/userland/metal/patches'
    def exact_patch(name):
        item=patches/name
        raw=sp.check_output(['git','--no-replace-objects','-C',ROOT,'show',FC+':'+item.relative_to(ROOT).as_posix()])
        if item.read_bytes()!=raw:raise ValueError('legacy FC patch differs from original fixed checkout: '+name)
        return item
    sp.run(['git','init','-q',src],check=True)
    patch_hashes={}
    for name in exact_patch('series').read_text().splitlines():
        if not name or name.startswith('#'):continue
        item=exact_patch(name)
        sp.run(['git','--no-replace-objects','-C',src,'apply',item],check=True)
        patch_hashes[name]=digest(item)
    shutil.copyfile(lock,src/'Cargo.lock')
    # Seed a fresh Cargo home with only source archives and the cached
    # registry index (not an existing extracted registry/src or config).
    # Cargo verifies/extracts the exact archives again, and cannot fetch.
    effective_home=home
    if not a.prepare_cache:
        effective_home=out/'cargo-home';effective_home.mkdir()
        reg=effective_home/'registry';reg.mkdir()
        for component in ('cache','index'):
            origin=home/'registry'/component
            if not origin.is_dir():raise ValueError('cached registry index absent')
            shutil.copytree(origin,reg/component)
        if cache_identity(effective_home,lock)!=seen:raise ValueError('copied public cache differs')
    # Do not inherit user registry override, wrapper, target or Rust flags.
    env={k:v for k,v in os.environ.items() if not (k.startswith(('CARGO_','RUSTFLAGS','RUSTC_','VK_')))}
    env.update(PATH=str(llvm)+os.pathsep+str(sysroot/'bin')+os.pathsep+os.environ['PATH'],
        RUSTC_WRAPPER='', CARGO_HOME=str(effective_home), CARGO_TARGET_DIR=str(out/'target'),
        CARGO_BUILD_JOBS=str(a.jobs), CARGO_PROFILE_DEV_DEBUG='0',CARGO_PROFILE_TEST_DEBUG='0',
        CARGO_PROFILE_DEV_INCREMENTAL='false',CARGO_PROFILE_TEST_INCREMENTAL='false',
        CARGO_PROFILE_DEV_RUSTFLAGS='-Zthreads=1 -Zuse-sync-unwind=yes',
        CARGO_NET_OFFLINE='false' if a.prepare_cache else 'true',
        GIT_ALLOW_PROTOCOL='https:file' if a.prepare_cache else 'file')
    cargo=str(sysroot/'bin/cargo')
    report={'pin':PIN,'fc_patch_base':FC,'rust':version,'tools':TOOL_HASHES,'status':'INCOMPLETE','mode':'prepare-cache' if a.prepare_cache else 'offline-replay',
            'cargo_lock_sha256':LOCK,'patches':patch_hashes,'lanes':{}}
    def record(): (out/'report.json').write_text(json.dumps(report,indent=2)+'\n')
    def lane(name,argv,extra=None,timeout=1200):
        log=out/(name+'.log')
        r=strictlog.execute(argv,log,env=dict(env,**(extra or {})),cwd=src,timeout=timeout)
        r.update(command=argv,log_sha256=digest(log))
        report['lanes'][name]=r;record()
        return r
    record()
    if a.prepare_cache:
        r=lane('public-fetch',[cargo,'fetch','--locked','--target','x86_64-unknown-linux-gnu'],timeout=900)
        if r['status']!='PASS':raise RuntimeError('explicit dependency preparation failed')
        report['cache_archives']=cache_identity(home,lock)
        report['status']='CACHE_PREPARED';record();return
    report['cache_archives']=seen
    report['icd_sha256']=ICD;report['icd_library_sha256']=ICD_LIB
    # Bind the known shared object by absolute path, not ambient loader search.
    fixed=json.loads(icd.read_text());fixed['ICD']['library_path']=str(lib)
    local_icd=out/'fixed-cpu-icd.json';local_icd.write_text(json.dumps(fixed,indent=2)+'\n')
    report['effective_icd_sha256']=digest(local_icd)
    env.update(VK_DRIVER_FILES=str(local_icd),VK_ICD_FILENAMES=str(local_icd))
    record()
    if lane('offline-metadata',[cargo,'metadata','--locked','--offline','--format-version','1','--filter-platform','x86_64-unknown-linux-gnu'],timeout=60)['status']!='PASS':
        raise RuntimeError('offline cache is missing target dependency closure; no fetch attempted')
    if a.cache_only:
        report['status']='CACHE_VERIFIED_NOT_TESTED';record();return
    commands=[
        ('unheld-colors',['-p','metal2vulkan-runtime','--lib','--','tests::unheld_colors'],{'RUSTFLAGS':'--cfg m2v_cpu_icd'},UNHELD,[5]),
        ('library-compat',['-p','metal2vulkan-air','-p','metal2vulkan','--lib','--','format_2_2',
             'a_reference_to_an_array_of_structs','engine_struct_array_reference','a_group_on_a_color_input_takes_the_fetch_s_order',
             'a_slot_texture_samples_through_an_argument_buffer_sampler','the_binder_writes_the_slot_and_the_argument_samplers'],{},COMPAT,[5,2])]
    if a.lane:commands=[x for x in commands if x[0]==a.lane]
    report['requested_lanes']=[x[0] for x in commands];record()
    for name,argv,extra,names,counts in commands:
        r=lane(name,[cargo,'test','--locked','--offline',*argv],extra)
        validate_tests(out/(name+'.log'),r,names,counts);record()
        print(name,r,flush=True)
    okay=all(r['status']=='PASS' for r in report['lanes'].values())
    report['status']=('PASS_SINGLE_LANE' if a.lane else 'PASS') if okay else 'FAIL'
    record()
    if not okay:raise RuntimeError('legacy tests failed')
if __name__=='__main__':main()
