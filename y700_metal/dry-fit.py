# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""One local, non-publishing check of package fit on a disposable regular FAT image."""
from pathlib import Path
import os,sys,tarfile,hashlib,tempfile,subprocess,mmap,struct,zipfile,shutil
if not __debug__:raise SystemExit('assertions required')
os.umask(0o077)
here=Path(__file__).resolve().parent
old=here.parents[1]/'metal-g11/locked-native'
sys.path.insert(0,str(old))
import preflight as pf
assert Path(pf.__file__).resolve()==old/'preflight.py'
fat=pf.fat
size=4096
def check(mode,prior,d):
    candidate=here/'release'/f'Y700-Gen4-H-v0.14.8-Metal-OP1-{mode}.zip'
    digest=candidate.with_suffix('.zip.sha256').read_text().split()[0]
    assert pf.s.digest(candidate)==digest
    with zipfile.ZipFile(candidate) as z:
        b=z.read('EFI/DARWIN/BOOT.BIN')
        sensors=z.read('EFI/DARWIN/erhai-sensors.pack')
        assert len(z.read('README.md'))<=65536
    count=(len(b)+size-1)//size
    path=d/(mode+'.fat')
    shutil.copyfile(prior,path)
    assert path.is_file() and not path.is_symlink() and not path.samefile(prior)
    with path.open('r+b') as fp,mmap.mmap(fp.fileno(),0) as m:
        values,entries,info=fat.geometry(m)
        fat.validate_name(entries)
        oldcl,length=fat.entry(entries[64:96])
        a,s=fat.entry(entries[224:256])
        assert s==len(sensors) and m[fat.cluster(a)*size:fat.cluster(a)*size+s]==sensors
        oldlen=(length+size-1)//size
        fat.chain(values,oldcl,oldcl+oldlen)
        oldpos=fat.cluster(oldcl)*size
        assert m[oldpos:oldpos+length]==pf.g11_original
        start=next(i for i in range(1024,fat.TOTAL-fat.DATA-count,1024) if not any(values[i:i+count])
                   and (i+count<=oldcl//1024*1024 or i>=(oldcl+oldlen+1023)//1024*1024))
        offset=fat.cluster(start)*size
        assert offset+count*size<=len(m)
        spans=[(offset,count*size),(fat.DIR*size,size),(size,size)]+[(f*size,256*size) for f in fat.FATS]
        restore=[(at,bytes(m[at:at+n])) for at,n in spans]
        m[offset:offset+count*size]=b.ljust(count*size,b'\0')
        values[start:start+count]=list(range(start+1,start+count))+[fat.EOC]
        values[oldcl:oldcl+oldlen]=[0]*oldlen
        table=struct.pack('<262144I',*values)
        for f in fat.FATS:m[f*size:(f+256)*size]=table
        entries[64:96]=fat.short(entries[64:96],b'BOOT    BIN',start,len(b))
        m[fat.DIR*size:(fat.DIR+1)*size]=entries
        struct.pack_into('<I',info,488,values[2:fat.TOTAL-fat.DATA+2].count(0))
        m[size:2*size]=info
        m.flush()
        values,entries,info=fat.geometry(m)
        fat.chain(values,start,start+count)
        assert fat.entry(entries[64:96])==(start,len(b))
        assert m[oldpos:oldpos+length]==pf.g11_original
        assert m[offset:offset+len(b)]==b and not any(m[offset+len(b):offset+count*size])
        assert m[fat.cluster(a)*size:fat.cluster(a)*size+s]==sensors
    subprocess.run(['/sbin/fsck_msdos','-n',path],check=True)
    with path.open('r+b') as fp:
        for at,data in restore:
            fp.seek(at)
            fp.write(data)
    assert pf.s.digest(path)==pf.NEW
    print('PASS',mode,'FAT32 local fit, two identical FATs, payload readback, undo matches G11 exactly')
with tempfile.TemporaryDirectory(prefix='Y700-FAT-trial-') as scratch:
    d=Path(scratch)
    reference=pf.w/'after/esp.fat'
    assert reference.is_file() and not reference.is_symlink() and pf.s.digest(reference)==pf.NEW
    assert pf.NEW+'  esp.fat' in (old/'after.sha256').read_text()
    with zipfile.ZipFile(pf.newzip) as z:pf.g11_original=z.read('EFI/DARWIN/BOOT.BIN')
    print('PASS exact G11 readback verified')
    for mode in ('Native',):check(mode,reference,d)
