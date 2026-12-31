# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Independently replay ordinary source contracts; never open a hardware device."""
import argparse, hashlib, importlib, json, os, platform, subprocess as sp
from pathlib import Path
HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[2]
MODULES=[('owner',311,318),('trace',319,338),('osk',339,350),('display',351,390),('media',391,430),('graphics',431,470),('peripherals',471,510)]
def git(*a):
    return sp.check_output(['git','--no-replace-objects','-C',ROOT,*a]).decode().strip()
def ref():
    if git('status','--porcelain','--untracked-files=all','--ignore-submodules=none'):
        raise ValueError('dirty source; refusing to bind receipt')
    return {'commit':git('rev-parse','HEAD'),'tree':git('rev-parse','HEAD^{tree}')}
def digest(b):return hashlib.sha256(b).hexdigest()
def dump(x):return (json.dumps(x,sort_keys=True,ensure_ascii=False,indent=2,allow_nan=False)+'\n').encode()
class Context:
    def row(self,id,title,source,actual,expected):
        if type(id)!=int or id!=self.cursor or id>self.last or not title.strip() or title in self.titles:raise ValueError((id,title,self.cursor))
        source=[source] if isinstance(source,(str,Path)) else list(source)
        if not source:raise ValueError('missing source provenance')
        files={}
        for entry in source:
            name=str(entry);p=(self.root/name).resolve(strict=True);rel=p.relative_to(self.root).as_posix()
            if Path(name).is_absolute() or rel!=name or not p.is_file():raise ValueError('not a checked-out source '+name)
            files[rel]=digest(p.read_bytes())
        # Canonical JSON rejects NaNs and distinguishes bool from integer; tuples serialize as lists.
        ok=dump(actual)==dump(expected)
        payload={'id':id,'title':title,'source':files,'source_commit':self.revision['commit'],
                 'source_tree':self.revision['tree'],'scope':self.scope,'actual':actual,'expected':expected,'status':'PASS' if ok else 'FAIL'}
        raw=dump(payload);(self.evidence/f'R{id}.json').write_bytes(raw)
        self.results.append(dict(id=id,title=title,status=payload['status'],sha256=digest(raw),receipt=f'rows/R{id}.json'))
        self.titles.add(title);self.cursor+=1
        print(f"R{id} {payload['status']} {title}",flush=True)
        if not ok:raise AssertionError((id,title,actual,expected))
def main():
    a=argparse.ArgumentParser(description=__doc__);a.add_argument('--system',required=True,type=Path)
    a.add_argument('--out',required=True,type=Path);a.add_argument('--through',type=int,choices=[b for _,_,b in MODULES],default=510)
    opt=a.parse_args();c=Context();c.root=ROOT;c.system=opt.system.resolve(strict=True);c.revision=ref()
    dest=opt.out.resolve(); 
    if opt.out.is_symlink() or dest.exists() or any(dest.is_relative_to(r) for r in (ROOT,c.system)):raise ValueError('new output outside input trees required')
    dest.mkdir(parents=True);c.evidence=dest/'rows';c.evidence.mkdir();c.titles=set();c.results=[];c.cursor=311
    for name,first,last in MODULES:
        if first>opt.through:break
        c.last=last;c.out=dest/name;c.out.mkdir()
        c.scope={
            'owner':'emitted FC helper with mock transport + modeled outer owner',
            'trace':'actual portable userland analyzer, synthetic event inputs',
            'osk':'actual portable OSK policy, synthetic HID descriptors and event sequences',
            'display':'actual portable display headers, mock lamp bus and cache callbacks; no MMIO',
            'media':'actual staged host-portable media source; synthetic buffers and collection/Mach-header fixtures, no device codec',
            'graphics':'actual portable userland GPU helper headers; synthetic data and mock worker Host, no GPU/IPC',
            'peripherals':'FC power/sensor/thermal portable code, synthetic snapshots and policy events, no charge control or sensors'
        }[name]
        importlib.import_module(name).run(c)
        if c.cursor!=last+1:raise ValueError((name,c.cursor,last+1))
    if ref()!=c.revision:raise ValueError('source changed while testing')
    result={'tested':c.revision,'rows':c.results,'count':len(c.results),'first':311,'last':opt.through,'host':platform.machine(),'system_pin':sp.check_output(['git','-C',c.system,'rev-parse','HEAD'],text=True).strip(),'target':'NOT RUN','hardware':'NOT RUN','release':'NONE'}
    (dest/'result.json').write_bytes(dump(result));print(f"PASS {len(c.results)} independent round receipts; no target/device.")
if __name__=='__main__':main()
