# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Build local Project-only updates from one hash-pinned copy of the H v0.14.8 build.
No physical device, partition or system path is opened for writing.
"""
from pathlib import Path
import sys, os, tempfile, hashlib, struct, subprocess as sp, json, zipfile, shutil
if not __debug__: raise RuntimeError("requires Python assertions")
root=Path(__file__).resolve().parent
proj=root.parent
sys.path.insert(0,str(proj/'y700_peripherals'))
import project as p, project_owner as po
import driver as m
os.umask(0o077)
h=root/'inputs/h'
bSHA='557084bda391efb14abd0c9cdca00cab733800bcaa77619228aaadfa6b3bcad3'
kcSHA='e68b7cd296dce3fff04078ec0b8f622264408132d34507a2d782a96e424b0c5c'
airSHA=m.suite_sha
release=root/'release'
dist=root/'native-metal/build/dist'
air=root/'native-metal/build/suite/a830_suite.metallib'
S,J=m.extensions,'opt/erhai/libexec/y700-op1/'
boot='EFI/DARWIN/BOOT.BIN'
sensor='EFI/DARWIN/erhai-sensors.pack'
names=['README.md','SHA256SUMS',boot,sensor]
def digest(f):
    with f.open('rb') as fp:return hashlib.file_digest(fp,'sha256').hexdigest()
def readme(mode):
    text=(root/'update.md').read_text().replace('@MODE@',mode).replace('@BODY@',(root/f'{mode}.md').read_text())
    data=text.encode()+b'\n## MITNC 1.0\n\n'+(proj/'LICENSES/LicenseRef-MITNC-1.0.txt').read_bytes()+b'\n'+(root/'THIRD-PARTY.md').read_bytes()+b'\n## NativeMetal and Mesa\n'+m.notices()
    assert len(data)<65536
    return data
def configure(files,exe):
    modes={n:0o100755 if n in exe else 0o100644 for n in files if n.startswith(J) or n==S+m.marker}
    ds={str(a) for n in modes for a in Path(n).parents if str(a)!='.'}
    po.MODES.update({**modes,**dict.fromkeys(ds,0o40755)})
    po.TARGETS={n for n in po.MODES if n==J.rstrip('/') or n.startswith(J) or n==S+m.marker}
    return {n for n in po.TARGETS if n in ds}
def layout(mode):
    assert mode=='Native'
    prefix=S
    files={prefix+n:dist/n for n in m.required}
    tool='y700-system-probe'
    files[J+tool]=root/'probe/out'/tool
    files[J+'run.sh']=root/'probe'/'system.sh'
    files[J+air.name]=air
    exe={prefix+m.plugin,J+tool}
    old={S+n for n in m.required-{m.marker}}|{m.legacy}
    assert digest(air)==airSHA and (dist/m.marker).read_text().strip()==digest(dist/m.plugin)
    meta=json.loads((dist/m.contents/'Resources/gpu-build.json').read_bytes())
    assert meta['commit']==m.commit
    assert meta['patch_sha256']==m.verify(m.src)
    assert meta['revision']=='OP1' and meta['io']=='direct-v2'
    assert all(f.is_file() and not f.is_symlink() for f in files.values())
    for name in exe:
        assert sp.check_output(['lipo','-archs',files[name]]).strip()==b'arm64e'
        p.run('codesign','--verify','--strict',files[name])
    p.run('codesign','--verify','--deep','--strict',dist/m.bundle)
    return files,exe,old,prefix,configure(files,exe)
def strip_provenance(d,items,paths):
    # 7zz renders APFS extended attributes as pseudo-files. Only ignore the
    # provenance attribute of exact payload paths; check every other stream.
    for f in paths:
        name=f+':com.apple.provenance'
        if name in items:
            assert f in items and (d/name).is_file() and (d/name).stat().st_size<=256
            del items[name]
            (d/name).unlink()
def baseline(d):
    assert (proj/'VERSION').read_text().strip()=='0.14.8'
    data=(h/boot).read_bytes()
    sens=(h/sensor).read_bytes()
    assert p.sha(data)==bSHA and sens
    # Match the original H manifest and the tablet's private calibration input.
    assert (h/'SHA256SUMS').read_bytes()==f'{bSHA}  {boot}\n{p.sha(sens)}  {sensor}\n'.encode()
    assert (proj.parent/'peripheral-build/private/erhai-sensors.pack').read_bytes()==sens
    b=d/'h.boot'
    b.write_bytes(data)
    kc,dt,rd,tc=p.gate.payload(b)
    assert p.sha(kc)==kcSHA and dt.count(b'Y700-macOS TB322FC H v0.14.8 (3f359fa16c2b)')==1
    seed,old=p.packed.split(rd)
    img=d/'scratch.img'
    img.write_bytes(p.unpack(old))
    original=p.extract(img,d/'original')
    p.metal.check(d/'original')
    assert not any(n.startswith('opt/erhai/libexec/y700-op') for n in original)
    assert {n for n in original if n.startswith(S+m.bundle+'/')}=={S+n for n in m.required-{m.marker}}|{m.legacy}
    assert not any(n.startswith(J) for n in original) and S+m.marker not in original
    return img,original,(kc,dt,seed,tc,data[16:1040],sens)
def plan(d,mode,orig,fields):
    files,exe,old,prefix,dirs=layout(mode)
    tc=fields[3]
    layers=p.gate.modules(tc)
    assert len(layers)==4
    base=struct.pack('<4I',3,16,16+len(layers[1]),16+len(layers[1])+len(layers[2]))+b''.join(layers[1:])
    own=p.gate.trusted(tc)-p.gate.trusted(base)
    assert p.records(base,own)==tc
    expected=orig.copy()
    for n in old:
        expected.pop(n)
        if n in (S+m.plugin,m.legacy):own.remove(p.identity(d/'original'/n))
    for n,f in files.items():
        assert n not in expected
        expected[n]=digest(f)
        if n in exe:own.add(p.identity(f))
    newtc=p.records(base,own)
    assert p.gate.modules(newtc)[1:]==layers[1:]
    assert p.gate.trusted(newtc)==p.gate.trusted(base)|own
    return files,exe,old,prefix,dirs,newtc,expected
def edit(d,img,orig,job):
    files,exe,old,prefix,dirs,newtc,expected=job
    mount=d/'mnt'
    mount.mkdir()
    assert img.parent==d and img.is_file() and not img.is_symlink() and img.stat().st_nlink==1
    p.run('/usr/bin/hdiutil','attach','-imagekey','diskimage-class=CRawDiskImage','-owners','off',
          '-nobrowse','-noautoopen','-mountpoint',mount,img)
    try:
        assert os.path.ismount(mount) and mount.resolve()==mount
        for n in old:
            target=mount/n
            assert target.resolve()==target and digest(target)==orig[n]
        assert not (mount/J).exists() and not (mount/S/m.marker).exists()
        # Only the pinned scratch copy is writable. Preserve system inode ownership.
        (mount/m.legacy).unlink()
        for n in sorted(dirs,key=lambda x:len(Path(x).parts)):
            sub=mount/n
            assert sub.resolve()==sub
            sub.mkdir()
            sub.chmod(0o755)
        for n,f in sorted(files.items()):
            target=mount/n
            assert target.resolve()==target and target.parent.is_dir() and target.exists()==(n in old)
            target.write_bytes(f.read_bytes())
            if n not in old:target.chmod(0o755 if n in exe else 0o644)
            assert digest(target)==expected[n]
    finally:
        p.run('/usr/bin/hdiutil','detach',mount)
    return po.normalize(img,d/'owned.img')
def verify_img(d,img,job):
    files,exe,old,prefix,dirs,newtc,expected=job
    po.verify(img)
    info=po.listing(img)
    assert not any(n.startswith('opt/erhai/libexec/y700-g') for n in info)
    out=d/'after'
    actual=p.extract(img,out)
    strip_provenance(out,actual,files)
    diff=[k for k in sorted(set(expected)|set(actual)) if expected.get(k)!=actual.get(k)]
    assert not diff,diff
    assert m.legacy not in actual and S+m.marker in actual
    for n in files:
        entry=info[n]
        assert entry['User ID']==entry['Group ID']=='0' and entry['Mode']==('-rwxr-xr-x' if n in exe else '-rw-r--r--'),n
    for n in exe:
        p.run('codesign','--verify','--strict',out/n)
        assert p.identity(out/n) in p.gate.trusted(newtc)
        if n.startswith(J+'y700-'):p.run(out/n,'selftest')
    bundle=out/prefix/m.bundle
    p.run('codesign','--verify','--deep','--strict',bundle)
    p.run(root/'probe/out/y700-metal-probe',bundle,out/J/air.name,'load')
    emit=d/'ir3'
    emit.mkdir()
    p.run(root/'native-metal/build/probes/g5-arm64e',bundle,'suite',out/J/air.name,emit)
    assert {f.name:digest(f) for f in emit.glob('*.bin')}==json.loads((root/'ir3.json').read_bytes())
    print('PASS APFS + file hashes',len(actual),'entries, payload',len(files),'signed executables',len(exe),'IR3=7')
def checkzip(dest,d,fields,job):
    kc,dt,seed,_,head,sens=fields
    newtc=job[5]
    with zipfile.ZipFile(dest) as z:
        assert z.namelist()==names and z.testzip() is None
        data=z.read(boot)
        assert z.read(sensor)==sens and data[16:1040]==head
        assert z.read('SHA256SUMS')==f'{p.sha(data)}  {boot}\n{p.sha(sens)}  {sensor}\n'.encode()
        assert z.read('README.md')==readme('Native')
    b=d/'decoded.boot'
    b.write_bytes(data)
    a,t,rd,tc=p.gate.payload(b)
    assert (a,t,tc)==(kc,dt,newtc)
    sd,projdata=p.packed.split(rd)
    assert sd==seed and 1040+sum(map(len,[a,t,rd,tc]))==len(data)
    img=d/'decoded.img'
    img.write_bytes(p.unpack(projdata))
    verify_img(d,img,job)
    print('PASS ZIP roundtrip: KC, DT, boot args, seed, sensors, Apple modules unchanged. BOOT',len(data),p.sha(data))
def build(mode,verify=False):
    release.mkdir(exist_ok=True)
    dest=release/f'Y700-Gen4-H-v0.14.8-Metal-OP1-{mode}.zip'
    with tempfile.TemporaryDirectory(prefix='Y700-OP1-') as tmp:
        d=Path(tmp).resolve()
        img,orig,fields=baseline(d)
        job=plan(d,mode,orig,fields)
        if verify:
            checkzip(dest,d,fields,job)
            return
        docs=readme(mode)
        amended=edit(d,img,orig,job)
        p.packed.pack(amended,d/'project.packed')
        body=(d/'project.packed').read_bytes()
        assert p.unpack(body)==amended.read_bytes()
        kc,dt,seed,tc,head,sens=fields
        sections=kc,dt,seed+body,job[5]
        data=struct.pack('<4I',*map(len,sections))+head+b''.join(sections)
        with zipfile.ZipFile(d/dest.name,'x',compression=zipfile.ZIP_DEFLATED,compresslevel=6) as z:
            for name,buf in zip(names,[docs,f'{p.sha(data)}  {boot}\n{p.sha(sens)}  {sensor}\n'.encode(),data,sens],strict=True):
                info=zipfile.ZipInfo(name)
                info.external_attr=0o100644<<16
                info.compress_type=zipfile.ZIP_DEFLATED
                z.writestr(info,buf)
        checkzip(d/dest.name,d,fields,job)
        with tempfile.NamedTemporaryFile(dir=release,delete=False) as fp:
            candidate=Path(fp.name)
            with (d/dest.name).open('rb') as src:shutil.copyfileobj(src,fp)
        assert digest(candidate)==digest(d/dest.name)
        candidate.replace(dest)
        dest.with_suffix('.zip.sha256').write_text(f'{digest(dest)}  {dest.name}\n')
        print('PASS',dest.name,digest(dest))
if __name__=='__main__':
    if sys.argv[1:] not in (['Native'],['verify']):
        raise SystemExit('usage: python3 -B image.py Native|verify')
    build('Native',sys.argv[1]=='verify')
