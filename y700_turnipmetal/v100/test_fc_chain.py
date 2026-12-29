# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Replay chain integrity with real staged FC sources and explicitly synthetic link receipts.
This never calls compile_all or a target linker and writes no production PASS receipts.
"""
import argparse
import copy
import json
from pathlib import Path
import shutil
import tempfile
from unittest.mock import patch
import fc_chain as c
import fc_source as f
import stage_inventory as inv
import bundle as b

def exercise(root,h,commit,turnipmetal,fixture,d):
    a=argparse.Namespace(fc_source=root,fc_source_sha256=h,fc_commit=commit,objects=d/'objects',
                         backend=d/'libadreno.a',linker_sha256='77'*32,link_dir=d/'link',
                         bundle=d/'TurnipMetal.bundle',record=d/'TurnipMetal.json',
                         turnipmetal=turnipmetal,sdk_settings=d/'SDKSettings.json',unsigned_compiler=d/'unsigned',
                         image_id='sha256:'+'33'*32)
    def write(p,v):p.write_text(json.dumps(v,sort_keys=True)+'\n');return c.digest(p)
    count=0
    def reject(name,fn):
        nonlocal count
        try:fn()
        except (ValueError,OSError,KeyError) as e:
            print('REJECT',name,':',str(e)[:105]);count+=1;return
        raise AssertionError('accepted '+name)
    bind=c.source_bundle(a)
    # A complete real paired tree is required; not the generic fragment.
    reject('generic-only',lambda:f.verify(root/'generic',bind['generic_sha256'],commit,True))
    reject('wrong reviewed commit',lambda:f.verify(root,h,'0'*40,True))
    test=d/'mixed-source';shutil.copytree(root,test,symlinks=True)
    path=test/'display/dp/drivers/soc/dp/DpRelock.h';path.write_text(path.read_text()+'\n// fixture only\n')
    reject('mutated display',lambda:f.verify(test,h,commit,True))
    (test/inv.NAME).unlink();mixed,_=inv.seal(test)
    reject('resealed outer tree with inconsistent display subreceipt',lambda:f.verify(test,mixed,commit,True))
    # Simulated distinct display tree is internally resealed. Outer record
    # still points to the originally paired generic/display identities.
    (test/'display'/inv.NAME).unlink();inv.seal(test/'display')
    (test/inv.NAME).unlink();mixed,_=inv.seal(test)
    reject('swapped display receipt',lambda:f.verify(test,mixed,commit,True))
    a.objects.mkdir();a.backend.write_bytes(b'backend archive fixture')
    a.backend_sha256=c.digest(a.backend);a.link_dir.mkdir()
    a.unsigned_compiler.write_bytes(b'compiler fixture');a.sdk_settings.write_text('{"Version":"26.1"}')
    p=a.link_dir/'frameworks/IOGPU.framework/IOGPU.tbd';p.parent.mkdir(parents=True);p.write_text('link recipe fixture')
    exe=a.link_dir/'TurnipMetal';exe.write_bytes(b'linked output fixture')
    t=root/'generic/turnipmetal'
    units={}
    for src in c.driver_objects.units(t):
        name=src.relative_to(t).as_posix()
        obj=a.objects/(src.stem+'.o');shutil.copyfile(fixture,obj)
        deps={'turnipmetal/'+name:c.digest(src)}
        if name=='driver/Device.mm':
            deps['turnipmetal/driver/MemorylessPool.h']=c.digest(t/'driver/MemorylessPool.h')
        if name=='driver/metal4/ArgumentTable.mm':
            for p0 in ('driver/Arguments.h','driver/metal4/MetalRange.h'):deps['turnipmetal/'+p0]=c.digest(t/p0)
        units[name]={'exit':0,'source':c.digest(src),'target':c.inspect_target(obj),'sha256':c.digest(obj),
                     'bytes':obj.stat().st_size,'dependencies':deps}
    r={'status':'PASS_OBJECTS_ONLY','source_binding':bind,'sdk_version':'26.1','sdk_settings_sha256':c.digest(a.sdk_settings),
       'sdk_tree_sha256':'33'*32,'flags':c.driver_objects.compile_flags('<sdk>'),'gpu_abi':c.digest(t/'gpu_abi.h'),'shader_abi':c.digest(t/'shader_abi.h'),'units':units}
    dr=a.objects/'driver-objects.json'
    a.objects_sha256=write(dr,r)
    with patch('fc_chain.source_bundle',return_value=bind), patch.dict(f.PINS['target'],{'settings_sha256':c.digest(a.sdk_settings)}), patch.dict(b.PINS['target'],{'settings_sha256':c.digest(a.sdk_settings)}), patch('fc_chain.inspect_linked_bundle',return_value={'fixture':True}):
        objs=c.verified_driver(a,bind)
        original={**c.plan(a,bind,objs),'status':'LINKED_BYTES_ONLY','executable_sha256':c.digest(exe),
                  'target':{'fixture':True},'framework_recipe_sha256':c.digest(p)}
        link=a.link_dir/'fc-link.json';a.link_sha256=write(link,original)
        for name,data in [(b.I,b.source(turnipmetal,'driver/Info.plist')),(b.D,exe.read_bytes()),
                          (b.C,b'compiler packaged fixture'),(b.K,b.identity(a.unsigned_compiler,b.source(turnipmetal,'shader_abi.h')))]:
            out=a.bundle/name;out.parent.mkdir(parents=True,exist_ok=True);out.write_bytes(data)
        def reference():
            q={'turnipmetal':b.PINS['turnipmetal']['commit'],'mesa':b.PINS['mesa']['commit'],'llvm':'21.1.8','chips':['0x44050001'],
               'gpu_abi':2,'sdk':c.digest(a.sdk_settings),'image':a.image_id,
               'files':{p.relative_to(a.bundle).as_posix():c.digest(p) for p in a.bundle.rglob('*') if p.is_file()}}
            a.record_sha256=write(a.record,q)
        reference()
        assert c.verify_bundle(a)['status']=='PASS_EXACT_FC_USERLAND_LINK_BYTES_ONLY'
        for label,change in [
            ('unbound upstream objects',lambda q:q.pop('source_binding')),
            ('different root receipt',lambda q:q['source_binding'].update(root_sha256='00'*32)),
            ('missing real unit',lambda q:q['units'].pop('driver/metal4/ArgumentTable.mm')),
            ('wrong compile flags',lambda q:q['flags'].pop()),
            ('wrong unit source',lambda q:q['units']['driver/metal4/ArgumentTable.mm'].update(source='99'*32)),
            ('missing FC pool dependency',lambda q:q['units']['driver/Device.mm']['dependencies'].pop('turnipmetal/driver/MemorylessPool.h')),
            ('missing FC range dependency',lambda q:q['units']['driver/metal4/ArgumentTable.mm']['dependencies'].pop('turnipmetal/driver/metal4/MetalRange.h')),
            ('wrong staged header hash',lambda q:q['units']['driver/metal4/ArgumentTable.mm']['dependencies'].update({'turnipmetal/driver/Arguments.h':'00'*32}))]:
            bad=copy.deepcopy(r);change(bad);a.objects_sha256=write(dr,bad)
            reject(label,lambda:c.verify_bundle(a))
        a.objects_sha256=write(dr,r)
        # Valid generic upstream inventory can describe entirely different
        # linked bytes; reference gate still passes while FC gate rejects.
        binary=a.bundle/b.D;binary.write_bytes(b'upstream reference output fixture')
        reference();assert b.verify(a)['file_count']==4
        reject('different final executable even with valid upstream inventory',lambda:c.verify_bundle(a))
        binary.write_bytes(exe.read_bytes());reference()
        for label,change in [('missing link receipt scope',lambda q:q.pop('source_binding')),
                             ('different SDK tree',lambda q:q.update(sdk_tree_sha256='00'*32)),
                             ('mixed driver receipt',lambda q:q.update(driver_objects_sha256='00'*32)),
                             ('wrong link order',lambda q:q['objects'].reverse()),
                             ('missing link argument',lambda q:q['argv'].pop()),
                             ('different archive',lambda q:q['backend'].update(sha256='00'*32))]:
            bad=copy.deepcopy(original);change(bad);a.link_sha256=write(link,bad)
            reject(label,lambda:c.verify_bundle(a))
        a.link_sha256=write(link,original)
        a.backend.write_bytes(b'other backend');reject('changed archive bytes',lambda:c.verify_bundle(a))
        a.backend.write_bytes(b'backend archive fixture')
        exe.write_bytes(b'other actual link');reject('changed linked output bytes',lambda:c.verify_bundle(a))
        exe.write_bytes(binary.read_bytes())
        assert c.verify_bundle(a)['status']=='PASS_EXACT_FC_USERLAND_LINK_BYTES_ONLY'
    print('PASS source root and synthetic chain fixtures:',count,'expected rejections; no real SDK/link/sign/device result')

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__)
    for k in ('root','turnipmetal','fixture'):p.add_argument(k,type=Path)
    p.add_argument('sha');p.add_argument('commit');a=p.parse_args()
    with tempfile.TemporaryDirectory() as folder:exercise(a.root.resolve(),a.sha,a.commit,a.turnipmetal.resolve(),a.fixture.resolve(),Path(folder))
