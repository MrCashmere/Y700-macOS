# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Verify the paired FC source -> actual driver objects -> link -> exact bundle bytes.

This is an integrity/provenance check, not an authorization, installation
or device test. No signing or target inputs are obtained by this program.
"""
import argparse
import json
from pathlib import Path
import re
import stat
import subprocess as sp
import bundle
import fc_source
import driver_objects
from target_object import inspect_target,inspect_linked_bundle

def check(ok,why):
    if not ok:raise ValueError(why)

def digest(path):
    check(stat.S_ISREG(path.lstat().st_mode),'not a regular file: '+path.name)
    return bundle.digest(path)

def file_at(path,expected):
    check(re.fullmatch('[0-9a-f]{64}',expected or '') is not None and digest(path)==expected,'file identity mismatch: '+path.name)
    return expected

def record(path,expected):
    file_at(path,expected)
    return json.loads(path.read_bytes(),object_pairs_hook=bundle.unique)

def save(path,data):
    with path.open('x') as f:json.dump(data,f,sort_keys=True,indent=2);f.write('\n')

def source_bundle(a):
    return fc_source.verify(a.fc_source,a.fc_source_sha256,a.fc_commit,require_mesa=True)

def verified_driver(a,binding):
    r=record(a.objects/'driver-objects.json',a.objects_sha256)
    t=a.fc_source/'generic/turnipmetal'
    check(r.get('source_binding')==binding and r.get('status')=='PASS_OBJECTS_ONLY','missing or different FC driver receipt')
    check(r.get('sdk_version')=='26.1' and r.get('sdk_settings_sha256')==fc_source.PINS['target']['settings_sha256'],'driver SDK pin drift')
    check(re.fullmatch('[0-9a-f]{64}',r.get('sdk_tree_sha256','')) is not None and r.get('flags')==driver_objects.compile_flags('<sdk>'),'wrong driver SDK tree or compile flags')
    check(r.get('gpu_abi')==digest(t/'gpu_abi.h') and r.get('shader_abi')==digest(t/'shader_abi.h'),'driver ABI drift')
    sources=driver_objects.units(t)
    names={s.relative_to(t).as_posix() for s in sources}
    check(set(r['units'])==names,'incomplete or extra driver units')
    ordered=[]
    for s in sources:
        name=s.relative_to(t).as_posix();row=r['units'][name];p=a.objects/(s.stem+'.o')
        check(row.get('exit')==0 and row.get('source')==digest(s),'wrong compiled source: '+name)
        check(row.get('sha256')==digest(p) and row.get('bytes')==p.stat().st_size and row.get('target')==inspect_target(p),'wrong actual object: '+name)
        deps=row['dependencies']
        check(deps.get('turnipmetal/'+name)==row['source'],'missing translation-unit dependency: '+name)
        for path,h in deps.items():
            scope,rel=path.split('/',1)
            if scope in ('turnipmetal','mesa'):
                base=(a.fc_source/'generic'/scope).resolve()
                q=(base/rel).resolve()
                check(q.is_relative_to(base) and digest(q)==h,'staged dependency changed: '+path)
            else:check(scope in ('sdk','clang-resource') and re.fullmatch('[0-9a-f]{64}',h),'unknown dependency provenance')
        ordered.append({'unit':name,'file':p.name,'sha256':row['sha256']})
    check({p.name for p in a.objects.glob('*.o')}=={v['file'] for v in ordered},'unexpected loose driver object')
    # The actual patched code must be in the dependency ledger, not merely
    # present in another uncompiled source directory.
    table=r['units']['driver/metal4/ArgumentTable.mm']['dependencies']
    for name in ('driver/Arguments.h','driver/metal4/MetalRange.h'):
        check(table.get('turnipmetal/'+name)==digest(t/name),'FC ArgumentTable adaptation not in dependency ledger')
    pool='driver/MemorylessPool.h'
    check(r['units']['driver/Device.mm']['dependencies'].get('turnipmetal/'+pool)==digest(t/pool),
          'FC memoryless pool missing from Device dependency ledger')
    return ordered

# Based on exact pinned TurnipMetal tools/metal_driver.py link(): keep the
# six framework names, runtime libraries, arm64e and macOS deployment settings.
FRAMEWORKS=['Foundation','CoreFoundation','Metal','IOSurface','IOKit','IOGPU']
LIBS=['objc','c++','z','System']
FLAGS=['-arch','arm64e','-platform_version','macos','26.0','26.1','-syslibroot','<sdk>',
       '-bundle','-dead_strip','-exported_symbol','_OBJC_CLASS_$_TurnipMetalDevice','-F','<frameworks>','-S','-o','<output>']

def plan(a,binding,objects):
    check(re.fullmatch('[0-9a-f]{64}',a.linker_sha256) is not None,'need immutable linker digest')
    check(a.backend.name=='libadreno.a','requires the pinned recipe backend archive')
    return {'format':'fc-userland-metal-link-v1','source_binding':binding,'driver_objects_sha256':a.objects_sha256,
            'backend':{'name':a.backend.name,'sha256':file_at(a.backend,a.backend_sha256)},
            'linker_sha256':a.linker_sha256,'sdk':fc_source.PINS['target']['settings_sha256'],
            'sdk_tree_sha256':record(a.objects/'driver-objects.json',a.objects_sha256)['sdk_tree_sha256'],
            'objects':objects,'argv':FLAGS+['objects/'+r['file'] for r in objects]+['backend/libadreno.a']+
            [x for n in FRAMEWORKS for x in ('-framework',n)]+['-l'+n for n in LIBS],
            'scope':'userland Metal driver only; display kext not compiled or linked'}

def link(a):
    binding=source_bundle(a);objs=verified_driver(a,binding);expected=plan(a,binding,objs)
    driver_objects.preflight(a.sdk.resolve(),expected['sdk'])
    file_at(a.linker,a.linker_sha256)
    sdk=a.sdk.resolve()
    def sdk_dependencies():
        data=record(a.objects/'driver-objects.json',a.objects_sha256)
        check(driver_objects.sdk_tree_sha(sdk)==data['sdk_tree_sha256'],'link SDK tree differs from object SDK tree')
        for row in data['units'].values():
            for path,h in row['dependencies'].items():
                if path.startswith('sdk/'):
                    p=(sdk/path[4:]).resolve()
                    check(p.is_relative_to(sdk) and digest(p)==h,'linked SDK differs from compiled SDK header')
    sdk_dependencies()
    # Load the exact already-verified source-only upstream link recipe.
    import types
    recipe=a.fc_source/'generic/turnipmetal/tools/metal_driver.py'
    m=types.ModuleType('fc_pinned_metal_driver');m.__file__=str(recipe)
    exec(compile(recipe.read_bytes(),str(recipe),'exec'),m.__dict__)
    m.LD=str(a.linker.resolve());m.SDK=a.sdk.resolve()
    a.out.mkdir(parents=True,exist_ok=False)
    executable=a.out/'TurnipMetal';frameworks=a.out/'frameworks'
    paths={ '<sdk>':str(m.SDK),'<frameworks>':str(frameworks),'<output>':str(executable),
            'backend/libadreno.a':str(a.backend.resolve()),
            **{'objects/'+r['file']:str((a.objects/r['file']).resolve()) for r in objs}}
    argv=[m.LD]+[paths.get(x,x) for x in expected['argv']]
    calls=[]
    def execute(*cmd,**kwargs):
        check(list(map(str,cmd))==argv and not calls,'upstream link recipe drift')
        calls.append(True);return sp.run(cmd,check=True,**kwargs)
    m.run=execute
    m.link([(a.objects/r['file']).resolve() for r in objs],[a.backend.resolve()],frameworks,executable,'-S')
    check(len(calls)==1 and executable.is_file(),'no real link output')
    check(source_bundle(a)==binding and verified_driver(a,binding)==objs and plan(a,binding,objs)==expected,'link input changed')
    file_at(a.linker,a.linker_sha256);driver_objects.preflight(a.sdk.resolve(),expected['sdk']);sdk_dependencies()
    save(a.out/'fc-link.json',{**expected,'status':'LINKED_BYTES_ONLY','target':inspect_linked_bundle(executable),'executable_sha256':digest(executable),
                              'framework_recipe_sha256':digest(frameworks/'IOGPU.framework/IOGPU.tbd')})
    print('FC real link receipt SHA-256',digest(a.out/'fc-link.json'))

def verify_link(a,binding,objs):
    r=record(a.link_dir/'fc-link.json',a.link_sha256)
    expected=plan(a,binding,objs)
    check(all(r.get(k)==v for k,v in expected.items()) and r.get('status')=='LINKED_BYTES_ONLY','FC linked source/object/input inventory mismatch')
    expected_path=a.link_dir/'frameworks/IOGPU.framework/IOGPU.tbd'
    file_at(expected_path,r.get('framework_recipe_sha256'))
    h=file_at(a.link_dir/'TurnipMetal',r.get('executable_sha256'))
    check(inspect_linked_bundle(a.link_dir/'TurnipMetal')==r.get('target'),'linked bundle target mismatch')
    return h

def verify_bundle(a):
    binding=source_bundle(a);objs=verified_driver(a,binding);h=verify_link(a,binding,objs)
    # Preserve upstream reference checks exactly. They are insufficient as
    # an FC gate without the separately verified links above.
    b=bundle.verify(a)
    file_at(a.bundle/bundle.D,h)
    return {'status':'PASS_EXACT_FC_USERLAND_LINK_BYTES_ONLY','source_binding':binding,
            'objects_sha256':a.objects_sha256,'link_sha256':a.link_sha256,
            'reference_bundle_record_sha256':a.record_sha256,'linked_executable_sha256':h,**b}

def main():
    p=argparse.ArgumentParser(description=__doc__)
    cmds=p.add_subparsers(dest='mode',required=True)
    def common(q):
        for key in ('fc-source','objects','backend'):q.add_argument('--'+key,type=Path,required=True)
        for key in ('fc-source-sha256','fc-commit','objects-sha256','backend-sha256','linker-sha256'):q.add_argument('--'+key,required=True)
    l=cmds.add_parser('link');common(l)
    for key in ('sdk','linker','out'):l.add_argument('--'+key,type=Path,required=True)
    v=cmds.add_parser('verify-bundle');common(v)
    for key in ('link-dir','bundle','record','turnipmetal','sdk-settings','unsigned-compiler'):v.add_argument('--'+key,type=Path,required=True)
    for key in ('link-sha256','record-sha256','image-id'):v.add_argument('--'+key,required=True)
    a=p.parse_args()
    for k,v in vars(a).items():
        if isinstance(v,Path):setattr(a,k,v.absolute())
    if a.mode=='link':link(a)
    else:print(json.dumps(verify_bundle(a),sort_keys=True))

if __name__=='__main__':main()
