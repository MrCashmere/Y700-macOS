#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build the same Project APFS volume with the board-specific rotation service."""
import sys,os,tomllib,json,struct
from service import base,repo,stage,original,run
volume=base/'desktop/volumes'
work=stage/'volume'
packed=work/'scratch-project.img'
trust=work/'graphics.trustcache'
def env():
    os.environ.update(APFS_PREBUILT_DIR=str(base/'prebuilt-host-tools'),
        APFS_GUEST_ROOT=str(volume/'tools/guest-6.14.0-29-generic'),
        PYTHONDONTWRITEBYTECODE='1')
def match_extent():
    # The installed FAT file has fixed length. Keep a normally omitted
    # zero-filled page (and/or split extents) so that both the logical
    # Project disk and the outer file size remain exact.
    from packed_ramdisk import regions,logical_hash
    raw=packed.read_bytes()
    expected=(volume/'scratch-project.img').stat().st_size
    if len(raw)==expected:return
    length,ext=regions(raw)
    before=logical_hash(length,ext)
    gap=expected-len(raw)
    assert 0<gap<1024*1024 and gap%16==0,gap
    end=ext[-1][0]+len(ext[-1][1])
    pages=gap//4096
    if pages and gap%4096:
        assert end+4096*(pages+1)<=length
        ext.append((end+4096,bytes(4096*pages)))
        gap-=4096*pages+16
    elif pages:
        assert end+4096*pages<=length
        pos,tail=ext[-1]
        ext[-1]=(pos,bytes(tail)+bytes(4096*pages))
        gap-=4096*pages
    while gap:
        i=next(k for k,(_,data) in enumerate(ext) if len(data)>4096)
        offset,data=ext[i]
        ext[i:i+1]=[(offset,data[:4096]),(offset+4096,data[4096:])]
        gap-=16
    data=raw[:24]+struct.pack('<Q',len(ext))+b''.join(struct.pack('<QQ',o,len(b)) for o,b in ext)+b''.join(b for _,b in ext)
    assert len(data)==expected and logical_hash(*regions(data))==before
    packed.write_bytes(data)
    print('PASS identical logical APFS content at fixed packed length',len(data))
def build(repack=True,replacements=()):
    env()
    work.mkdir(parents=True,exist_ok=True)
    source=base/'desktop/desktop.toml'
    text=source.read_text()
    a=tomllib.loads(text)
    replace=[(original,stage/'sm8750-rotated'),*replacements]
    for before,after in replace:
        assert text.count(str(before)+'"')==1 and after.is_file()
        text=text.replace(str(before)+'"',str(after)+'"')
    recipe=work/'recipe.toml'
    recipe.write_text(text)
    recipe.chmod(0o600)
    b=tomllib.loads(recipe.read_text())
    changes=[(x,y) for x,y in zip(a['file'],b['file'],strict=True) if x!=y]
    diff=[x['path'] for x,y in changes]
    assert all(x['path']==y['path'] and x.keys()==y.keys() for x,y in changes)
    assert {(x['source'],y['source']) for x,y in changes}=={(str(p),str(q)) for p,q in replace}
    if repack:run(sys.executable,repo/'image/build_volumes.py','Project',volume/'apple',work,'--recipe',recipe)
    print('packed Project size change',packed.stat().st_size-(volume/'scratch-project.img').stat().st_size)
    sys.path.insert(0,str(repo/'image'))
    match_extent()
    import trust_gate
    scanner=trust_gate.prepare_scanner(work)
    inventory=trust_gate.scan(volume/'disk.img',volume/'scratch-disk.img',work,scanner,
        root_inventory=volume/'root-inventory.json',project_image=packed)
    trust.write_bytes(trust_gate.make_trust(inventory['records'], (volume/'apple.trustcache').read_bytes()))
    before=json.loads((volume/'inventory.json').read_text())['records']
    print('PASS Project overlay only changed',diff,'inventory records',len(before),len(inventory['records']))
    assert len(before)==len(inventory['records'])
    print('trust size change',trust.stat().st_size-(volume/'graphics.trustcache').stat().st_size)
if __name__=='__main__':build()
