# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Compile the complete paired target ObjC++ driver, with a user-supplied authorized SDK.
No stubs for framework/kernel APIs, fallback host model, signatures or installation.
"""
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import shutil
from target_object import inspect_target
import tomllib
import stage_inventory
import subprocess as sp

EXPECTED_UNITS=51
DEPLOYMENT='26.0'
VERSION='26.1'
PINNED_SETTINGS=tomllib.loads(Path(__file__).with_name('inputs.toml').read_text())['target']['settings_sha256']
REQUIRED_HEADERS=(
    'System/Library/Frameworks/Foundation.framework/Headers/Foundation.h',
    'System/Library/Frameworks/Metal.framework/Headers/Metal.h',
    'System/Library/Frameworks/IOSurface.framework/Headers/IOSurface.h',
    'System/Library/Frameworks/IOKit.framework/Headers/IOKitLib.h',
    'usr/include/c++/v1/vector',
)


def digest(p):
    with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()


def preflight(sdk,expected_settings):
    if not sdk.is_dir() or not re.fullmatch('[0-9a-f]{64}',expected_settings or ''):
        raise ValueError('provide a locally authorized SDK and independent SDKSettings.json SHA-256')
    if expected_settings!=PINNED_SETTINGS:
        raise ValueError('SDKSettings identity is not the matching upstream/FC pin')
    settings=sdk/'SDKSettings.json'
    if not settings.is_file() or digest(settings)!=expected_settings:
        raise ValueError('SDKSettings missing or mismatched')
    if json.loads(settings.read_bytes()).get('Version')!=VERSION:
        raise ValueError('requires official MacOSX26.1.sdk')
    for path in REQUIRED_HEADERS:
        header=sdk/path
        if not header.is_file() or not header.resolve().is_relative_to(sdk):
            raise ValueError('incomplete authorized SDK: '+path)
    return expected_settings


def units(t):
    names=sorted((t/'driver').rglob('*.mm'))
    if len(names)!=EXPECTED_UNITS or len({p.stem for p in names})!=len(names):
        raise ValueError('changed pinned target driver inventory')
    return names


def normalize_deps(dep,roots):
    raw=dep.read_text().replace('\\\n',' ')
    _,sep,val=raw.partition(':')
    if not sep: raise ValueError('missing dependency ledger')
    result={}
    for entry in shlex.split(val):
        p=Path(entry).resolve()
        for scope,root in roots.items():
            if p.is_relative_to(root):
                result[scope+'/'+p.relative_to(root).as_posix()]=digest(p)
                break
        else: raise ValueError('undeclared dependency outside fixed trees, SDK and Clang resources')
    return result


def sdk_tree_sha(sdk):
    # Digest only; authorized SDK contents never go into a repository.
    tree,_=stage_inventory.inventory(sdk.resolve())
    return hashlib.sha256(tree).hexdigest()

def compile_flags(sdk):
    return ['-target',f'arm64e-apple-macos{DEPLOYMENT}','-isysroot',str(sdk),'-std=c++20','-O2',
            '-fobjc-arc','-fno-exceptions','-fvisibility=hidden','-fstack-protector-strong','-Wall','-Werror']

def compile_all(t,mesa,sdk,settings,clang,out,binding,recheck_source):
    if recheck_source()!=binding: raise ValueError('FC root changed before compilation')
    sdk=sdk.resolve()
    preflight(sdk,settings)
    tool=sp.check_output([clang,'--version'],text=True).splitlines()[0]
    if not re.search(r'\bclang version 21\.1\.8(?:\s|$)',tool):
        raise ValueError('requires matching Clang 21.1.8')
    resource=Path(sp.check_output([clang,'-print-resource-dir'],text=True).strip()).resolve()
    include=mesa/'include'
    if not (include/'vulkan/vulkan.h').is_file(): raise ValueError('pinned Mesa Vulkan headers missing')
    flags=compile_flags(sdk)
    sdk_hash=sdk_tree_sha(sdk)
    all_units=units(t)
    out.mkdir(parents=True,exist_ok=False)
    roots={'turnipmetal':t.resolve(),'mesa':mesa.resolve(),'sdk':sdk,'clang-resource':resource}
    record={'status':'INCOMPLETE','sdk_version':VERSION,'sdk_settings_sha256':settings,
            'source_binding':binding,'sdk_tree_sha256':sdk_hash,'toolchain':tool,'compiler_sha256':digest(Path(shutil.which(str(clang)) or clang).resolve(strict=True)),
            'flags':[x if x!=str(sdk) else '<sdk>' for x in flags],'gpu_abi':digest(t/'gpu_abi.h'),'shader_abi':digest(t/'shader_abi.h'),'units':{}}
    def save(): (out/'driver-objects.json').write_text(json.dumps(record,indent=2,sort_keys=True)+'\n')
    save()
    for src in all_units:
        name=src.relative_to(t).as_posix()
        obj=out/(src.stem+'.o');dep=obj.with_suffix('.d')
        log=out/(src.stem+'.log')
        with log.open('xb') as f:
            proc=sp.run([clang,*flags,'-I',include,'-MD','-MF',dep,'-c',src,'-o',obj],stdout=f,stderr=sp.STDOUT)
        row={'exit':proc.returncode,'source':digest(src),'log_sha256':digest(log)}
        record['units'][name]=row
        save()
        if proc.returncode: raise RuntimeError('target unit failed: '+name)
        row['target']=inspect_target(obj)
        row.update({'bytes':obj.stat().st_size,'sha256':digest(obj),'dependencies':normalize_deps(dep,roots)})
        save()
    # Recheck all actual headers/translation units after compilation so
    # concurrent edits, alias drift and partial/mixed objects cannot pass.
    preflight(sdk,settings)
    for row in record['units'].values():
        for name,h in row['dependencies'].items():
            scope,path=name.split('/',1)
            if digest(roots[scope]/path)!=h: raise ValueError('dependency changed during build')
    if sdk_tree_sha(sdk)!=sdk_hash: raise ValueError('SDK contents changed during compilation')
    if recheck_source()!=binding: raise ValueError('FC root changed during compilation')
    record['status']='PASS_OBJECTS_ONLY'
    save()
    print('PASS all',len(all_units),'proper arm64e Objective-C++ driver objects; not linked/contract/device')
