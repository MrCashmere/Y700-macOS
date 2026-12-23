# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Replace only project-owned files in a fresh copy of E, never mount a physical disk."""
from pathlib import Path
import os, sys, struct, hashlib, re, tempfile, subprocess as sp
import native_metal as metal
import y700_release as release
here=Path(__file__).resolve().parent
root=here.parents[1]
artifacts=Path(os.environ.get('Y700_BUILD_OUT',root/'peripheral-build')).resolve()
sys.path.insert(0,str(here.parent/'y700-macos/image'))
import trust_gate as gate, packed_ramdisk as packed
original=Path(os.getenv('Y700_E_BOOT',root/'settings/candidate/E-dual-settings.BOOT.BIN')).resolve()
digest=os.getenv('Y700_E_SHA256') or (root/'peripheral-build/private/E.sha256').read_text().strip()
if not re.fullmatch('[0-9a-f]{64}',digest):raise ValueError('expected a trusted E SHA-256')
def sha(data): return hashlib.sha256(data).hexdigest()
def run(*args):
    sp.run(args,check=True)
def identity(p):
    v=sp.check_output(['codesign','-dvvv',p],stderr=sp.STDOUT,text=True)
    assert 'Hash type=sha256' in v
    return (re.search('^CDHash=([0-9a-f]{40})$',v,re.M)[1],2)
def records(tc,files):
    return gate.make_trust([dict(cdhash=h,hash_type=t,cpu=0x100000c,path='Project') for h,t in files],tc)
def unpack(project):
    n,ext=packed.regions(project)
    assert n==106954752
    data=bytearray(n)
    for pos,chunk in ext:data[pos:pos+len(chunk)]=chunk
    return data
perf='opt/erhai/libexec/y700-perf'
perf_job='System/Library/LaunchDaemons/local.y700.perf.plist'
extra={metal.isolated+name for name in metal.required} | {perf,perf_job}
executables={metal.isolated+metal.plugin,perf}
def replacements(apps,camera):
    table={'libexec/sm8750-rotated':apps/'sm8750-rotated'}
    for item in ['_CodeSignature/CodeResources','MacOS/ErhaiStatus','Resources/en.lproj/Localizable.strings','Resources/zh-Hans.lproj/Localizable.strings']:
        f='ErhaiStatus.app/Contents/'+item
        table['Applications/'+f]=apps/f
    if camera:
        for p in sorted(camera.rglob('*')):
            if not p.is_file():continue
            f=str(p.relative_to(camera))
            if f.startswith('Library/'):continue
            assert f.startswith(('Applications/','usr/local/libexec/','usr/local/bin/'))
            table[f.removeprefix('usr/local/')]=p
    assert all(p.is_file() and not p.is_symlink() for p in table.values())
    files={'opt/erhai/'+name:p for name,p in table.items()}
    if camera:
        files['opt/erhai/Applications/ErhaiStatus.app/Contents/Info.plist']=apps/'ErhaiStatus.app/Contents/Info.plist'
        for name in ('VERSION','NOTICE','README','README.en'):
            files[release.IDENTITY+'/'+name]=apps/name
        release.read_version(apps/'VERSION')
        files.update(metal.files())
        for f in (perf,perf_job):
            path=artifacts/'perf'/Path(f).name
            assert path.is_file() and not path.is_symlink()
            files[f]=path
        run('plutil','-lint',files[perf_job])
    return files
def inventory(base):
    return {str(p.relative_to(base)):sha(p.read_bytes()) for p in base.rglob('*') if p.is_file()}
def extract(img,d):
    sp.run([root/'bin/7zz','x','-o'+str(d),img],check=True,stdout=sp.DEVNULL)
    return inventory(d)
def build(out,apps,camera=None):
    if not __debug__: raise RuntimeError('enable assertions')
    assert sha(original.read_bytes())==digest
    _,_,rd,tc=gate.payload(original)
    layers=gate.modules(tc)
    assert len(layers)==4
    base=struct.pack('<4I',3,16,16+len(layers[1]),16+len(layers[1])+len(layers[2]))+b''.join(layers[1:])
    own=gate.trusted(tc)-gate.trusted(base)
    assert records(base,own)==tc
    files=replacements(apps,camera)
    with tempfile.TemporaryDirectory(prefix='y700-project-') as tmp:
        d=Path(tmp).resolve(); img=d/'Project.img'; mount=d/'mnt'; mount.mkdir()
        img.write_bytes(unpack(packed.split(rd)[1]))
        expected=extract(img,d/'original')
        if camera:
            assert (d/'original'/release.IDENTITY/'NOTICE').read_bytes()==(here.parent/'y700-macos/NOTICE').read_bytes()
            assert metal.extensions+metal.marker not in expected
            assert metal.legacy in expected and extra.isdisjoint(expected)
            assert not any(name.startswith(metal.extensions) for name in files)
        for name,p in files.items():
            if name not in expected:
                assert name.endswith('.app/Contents/_CodeSignature/CodeResources') or name in extra
                if name in executables:
                    run('codesign','--verify','--strict',p)
                    own.add(identity(p))
                expected[name]=sha(p.read_bytes())
                continue
            old=d/'original'/name
            if old.read_bytes()[:4]==bytes.fromhex('cffaedfe'):
                run("codesign","--verify","--strict",p)
                own.remove(identity(old))
                own.add(identity(p))
            expected[name]=sha(p.read_bytes())
        newtc=records(base,own)
        assert gate.modules(newtc)[1:]==layers[1:]
        # Attach the temporary regular file only. No raw volume paths or shell scripts.
        run('/usr/bin/hdiutil','attach','-imagekey','diskimage-class=CRawDiskImage','-owners','off','-nobrowse',
            '-noautoopen','-mountpoint',mount,img)
        try:
            assert os.path.ismount(mount) and not mount.is_symlink()
            if camera:
                assert not (mount/metal.isolated).exists()
                directories={a for f in metal.required for a in Path(f).parents}
                for directory in sorted(directories,key=lambda d:len(d.parts)):
                    new=mount/metal.isolated/directory
                    assert new.resolve()==new
                    new.mkdir(mode=0o755)
                    new.chmod(0o755)
            for name,p in files.items():
                target=mount/name
                assert target.resolve()==target
                if not (d/'original'/name).exists():
                    assert not target.exists()
                    if name in extra:
                        assert camera and target.parent.is_dir()
                    else:
                        assert name.endswith('.app/Contents/_CodeSignature/CodeResources')
                        target.parent.mkdir(mode=0o755)
                        target.parent.chmod(0o755)
                    target.write_bytes(p.read_bytes())
                    target.chmod(0o755 if name in executables else 0o644)
                    continue
                assert target.read_bytes()==(d/'original'/name).read_bytes(),name
                # Preserve inode, ownership and mode, never copy macOS host xattrs.
                target.write_bytes(p.read_bytes())
            if camera:
                metal.check_pair(mount/metal.isolated)
                for name in extra:
                    assert (mount/name).stat().st_mode & 0o777 == (0o755 if name in executables else 0o644)
        finally:
            run('/usr/bin/hdiutil','detach',mount)
        if camera:
            import project_owner
            img=project_owner.normalize(img,d/'Project-owned.img')
        run('/sbin/fsck_apfs','-n',img)
        actual=extract(img,d/'verified')
        # APFS can record com.apple.provenance on in-place writes. 7zz lists xattrs as streams.
        for f in files:
            stream=f+":com.apple.provenance"
            if stream not in expected and stream in actual:
                actual.pop(stream)
                (d/'verified'/stream).unlink()
        diffs=[k for k in sorted(set(expected)|set(actual)) if expected.get(k)!=actual.get(k)]
        assert not diffs,diffs
        if camera:
            metal.check_pair(d/'verified'/metal.isolated)
        for name in files:
            p=d/'verified'/name
            if p.read_bytes()[:4]==bytes.fromhex('cffaedfe'):
                run("codesign","--verify","--strict",p)
                assert identity(p) in gate.trusted(newtc)
        packed.pack(img,d/'project.packed')
        proj=(d/'project.packed').read_bytes()
        assert unpack(proj)==img.read_bytes()
        out.mkdir(exist_ok=True,parents=True)
        (out/'project.packed').write_bytes(proj)
        (out/'project.trustcache').write_bytes(newtc)
        print('PASS project files',len(expected),'updated',len(files),'packed',len(proj),'unchanged Apple modules')
if __name__=='__main__':
    os.umask(0o077)
    build(*[Path(a).resolve() for a in sys.argv[1:]])
