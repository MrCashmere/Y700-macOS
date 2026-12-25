#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Rebuild a verified E baseline and emit self-contained local DARWIN file sets."""
from pathlib import Path
import os, runpy, shutil, struct, sys, tempfile, importlib.util, subprocess
import y700_release as release
import usb_accessories
from project import original, digest, gate, packed, sha, here, root, run, artifacts

src=here.parent
sys.path[:0]=[str(src/'y700_dual'),str(src/'y700_sdhc')]
import overlay
spec=importlib.util.spec_from_file_location('y700_board',src/'y700_sdhc/build.py')
board=importlib.util.module_from_spec(spec)
spec.loader.exec_module(board)
os.environ['PATH']=str(root/'bin')+os.pathsep+os.environ['PATH']
if not __debug__:raise RuntimeError('enable assertions')

def link(w,log,kind):
    root=src/'y700-macos'
    staged=None
    if kind=='combined':
        # Both the descriptor builder and the prelink subprocess read VERSION
        # relative to their tools directory. Keep E and its reference intact.
        board_root=w/'y700-release'
        shutil.copytree(root/'tools',board_root/'tools')
        for path in ('drivers','kernel','pins'):
            (board_root/path).symlink_to(root/path,target_is_directory=True)
        (board_root/'VERSION').write_text(release.VERSION+'\n')
        root=board_root
        staged=usb_accessories.build(w)
    return link_prepared(w,log,kind,root,staged)

def link_prepared(w,log,kind,root,staged):
    """Link an already staged tree, preserving the board's USB and module list."""
    p=root/'tools/build-support/collection.py'
    f=runpy.run_path(str(p))['main']
    if kind == 'combined':
        f.__globals__['KEEP'] = staged/usb_accessories.KEEP
        f.__globals__['XHCI_ABI'] = staged/usb_accessories.ABI
    modules=list(f.__globals__['MODULES'])
    idx=modules.index('ErhaiAdsp')+1
    extra=['Sm8750Torch','Sm8750Sensors'] if kind!='reference' else []
    if kind=='combined':
        extra.append('Sm8750Camera')
        modules.insert(modules.index('ErhaiPower')+1,'Sm8750Dp')
    modules[idx:idx]=['ErhaiAudio','ErhaiAudioOutput','ErhaiBacklight','Sm8750Dpu',*extra]
    f.__globals__['MODULES']=tuple(modules)
    old=sys.argv
    sys.argv=[str(p),str(w),'--persistent-data']
    try:f()
    finally:
        sys.argv=old
        if (w/'collection-persistent.log').exists():shutil.copyfile(w/'collection-persistent.log',log)
    kc=(w/'kernelcollection-persistent.bin').read_bytes()
    if kind == 'combined':
        usb_accessories.test_link(w)
    print('KC',kind,len(kc),sha(kc),flush=True)
    return kc

def args(e,tree):
    key=b'erhai-boot-args'.ljust(32,b'\0')
    assert tree.count(key)==1
    i=tree.index(key)+32
    n,=struct.unpack_from('<I',tree,i)
    old=tree[i+4:i+4+n]
    assert old[-1:]==b'\0' and b'project-image=1' in old
    end=i+4+((n+3)&~3)
    head=e[16:1040].rstrip(b'\0')
    split=runpy.run_path(str(src/'y700-macos/tools/boot-build-kc.py'))['split_boot_args']
    combined=head.decode()+' '+old[:-1].decode()
    assert split(combined)==(head,old[:-1].decode())
    newhead,newtail=split(board.sleep_boot_args(combined))
    assert len(newhead)<896 and b'sm8750-rotate=3' in newhead.split()
    newargs=newhead.decode()+' '+newtail
    for t in ('ys=1','sm8750-sleep=1','sm8750-sleep-state=2','sm8750-gpu-suspend=1','native-ufs-suspend=1',
              'sm8750-torch=2','sm8750-sensors=4','project-image=1','yhh=6','yuh=1'):
        assert newargs.split().count(t)==1,t
    v=newtail.encode()+b'\0'
    updated=tree[:i]+struct.pack('<I',len(v))+v+bytes(-len(v)%4)+tree[end:]
    assert updated[i+4:i+4+len(v)]==v and len(updated)==len(tree)
    return newhead,updated,newargs

def publish(out,kind,kc,dt,rd,tc,head,newargs):
    dest=out/'EFI/DARWIN'
    dest.mkdir(exist_ok=True,parents=True)
    seed=packed.split(rd)[0]
    project=(out/'project.packed').read_bytes()
    trust=(out/'project.trustcache').read_bytes()
    assert gate.modules(trust)[1:]==gate.modules(tc)[1:]
    fields=(kc,dt,seed+project,trust)
    assert packed.split(fields[2])==[seed,project]
    blob=struct.pack('<4I1024s',*map(len,fields),head)+b''.join(fields)
    sensor=(out.parent/'private/erhai-sensors.pack').read_bytes()
    assert b'bu52053nvx_0.hall.config' in sensor and 0<len(sensor)<=4*1024*1024
    files={'BOOT.BIN':blob,'erhai-sensors.pack':sensor}
    lines=[]
    for name,data in files.items():
        tmp=out/(name+'.tmp')
        tmp.write_bytes(data)
        if name=='BOOT.BIN':assert tuple(gate.payload(tmp))==fields
        assert tmp.read_bytes()==data
        tmp.replace(dest/name)
        lines.append(f'{sha(data)}  EFI/DARWIN/{name}\n')
    (out/'SHA256SUMS').write_text(''.join(lines))
    (out/'boot-args.txt').write_text(newargs+'\n')
    print('PASS',kind,'roundtrip',len(blob),'bytes',*lines)

def reference(w,log):
    for folder in ('builder','native-kexts','persistent-kexts','driver-inputs'):
        shutil.copytree(root/'work'/folder,w/folder)
    overlay.WORK=w
    k=overlay.KEXT=w/'native-kexts'
    overlay.POWER=k/'ErhaiPower'
    board.display.work=board.av.W=w
    board.display.k=board.av.K=k
    board.display.d=k/'Sm8750Dpu'
    # Recreate E with its original USB arbitrator. The combined driver
    # is compiled from the present sources only after this comparison.
    ref=os.environ.get('Y700_E_DUAL')
    data=Path(ref).read_bytes() if ref else subprocess.check_output(
        ['git','-C',src,'show','91302eaf9eb7cca902a1af8ba29ef7fc96952405:y700_dual/dual.c'])
    assert sha(data)=='f49ea2e30f09b827788fd32ec4b380b2cc5c026b42ee79ad2cacdfe2e88d96fe'
    (w/'dual.c').write_bytes(data)
    overlay.prepare(w/'dual.c')
    board.refresh_build.apply_refresh_overlay()
    return link(w,log,'reference')

def main(kind, *, inspect=None):
    assert kind in ('combined','upstream')
    os.umask(0o077)
    out=artifacts/kind
    out.mkdir(exist_ok=True,parents=True)
    e=original.read_bytes()
    assert sha(e)==digest
    base,dt,rd,tc=gate.payload(original)
    head,dt,newargs=args(e,dt)
    if kind=='combined':
        revision=release.read_version(artifacts/'apps-exp/VERSION')
        dt=release.stamp_tree(dt,revision)
    with tempfile.TemporaryDirectory(prefix='y700-kc-') as tmp:
        w=Path(tmp).resolve()
        assert reference(w,out/'reference.log')==base
        k=overlay.KEXT
        if kind=='combined':
            runpy.run_path(str(src/'y700_idle/prepare.py'))['stage_after_reference'](w,base)
        board.apply_sleep_overlay()
        board.apply_mic_overlay()
        board.apply_torch_overlay()
        board.apply_sdhc_overlay()
        board.apply_aks_overlay()
        if kind=='combined':
            from additions import apply
            apply(w,k,out.parent)
            runpy.run_path(str(src/'y700_refresh/f11.py'))['apply'](w,k)
            runpy.run_path(str(src/'y700_refresh/cursor_probe.py'))['apply'](w,k)
            from energy import apply as energy
            energy(w,k)
        kc=link(w,out/'collection.log',kind)
        for tag in ('Y700Sdhc:', 'Y700Sdhc: suspend','Y700Sdhc: resume ok','Legion Y700 TF ','SM8750 SDCC2 TF',
                    'Y700Aks: empty-password','ADC1/ADC2 and DEC0/DEC1 active','org.erhai.driver.Sm8750Torch',
                    'org.erhai.driver.Sm8750Sensors','Y700Power: short press','Y700Native: auxiliary',
                    'Y700 UCSI: sibling','Y700RefreshDPU:'):
            assert tag.encode() in kc,tag
        if kind=='combined':
            release.check_collection(kc)
            assert b'sm8750_dpu_idle_counts' in kc
            for tag in ('Y700 FSA4480','Y700ExternalDisplay','Sm8750Camera','Y700 Hall','Y700 AW86937','Sm8750Dp'):
                assert tag.encode() in kc,tag
        # A lab comparison may reuse the verified, disposable tree. Never
        # publish a tree after giving it to a caller that can change it.
        if inspect is not None:
            return inspect(w,kc)
        publish(out,kind,kc,dt,rd,tc,head,newargs)
if __name__=='__main__': main(sys.argv[1])
