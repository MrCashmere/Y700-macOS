#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Produce and test an inert FC source overlay, not a bootable VM or a kernel extension."""
import argparse, hashlib, json, os, shutil, subprocess as sp, tomllib
from pathlib import Path
HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[2]
S='f54fbf6c57a8a744725562eb211d82712d6c9869'
BASE='4ab91a84ef5fb36d3422b762a542f6f959255a90'
ENV={**os.environ,'GIT_NO_LAZY_FETCH':'1','GIT_ALLOW_PROTOCOL':'','GIT_TERMINAL_PROMPT':'0','PYTHONDONTWRITEBYTECODE':'1'}
def git(repo,*args):
    return sp.check_output(['git','--no-replace-objects','-C',repo,*args],env=ENV)
def pick(src,start,end):
    if src.count(start)!=1 or src.count(end)!=1: raise ValueError('missing or nonunique source boundary: '+start)
    return src[src.index(start):src.index(end,src.index(start))]
def replace(path,old,new):
    s=path.read_text()
    if s.count(old)!=1: raise ValueError('unexpected source: '+str(path)+' '+old)
    path.write_text(s.replace(old,new))
def extract(repo,rev,paths,dest):
    # Fetch committed regular blobs explicitly; git archive may lazily request unrelated
    # attributes in partial clones. Undefined Git replace refs and network stay disabled.
    rows=[r.split(b'\t',1) for r in git(repo,'ls-tree','-r','-z',rev,'--',*paths).split(b'\0') if r]
    includes=set()
    for meta,name in rows:
        mode,kind,oid=meta.split(); key=name.decode(); n=Path(key)
        if mode not in (b'100644',b'100755') or kind!=b'blob' or n.is_absolute() or '..' in n.parts:
            raise ValueError('unexpected entry: '+key)
        for requested in paths:
            if key==requested or key.startswith(requested+'/'): includes.add(requested)
        at=dest/n; at.parent.mkdir(parents=True,exist_ok=True); at.write_bytes(git(repo,'cat-file','blob',oid.decode()))
        if mode==b'100755': at.chmod(0o755)
    if includes!=set(paths): raise ValueError('missing inputs: '+str(set(paths)-includes))
def sha(p): return hashlib.sha256(p.read_bytes()).hexdigest()
def stage(system,out):
    if git(system,'rev-parse','HEAD^{commit}').decode().strip()!=S: raise ValueError('require S120 exact clean checkout')
    if git(system,'status','--porcelain','--untracked-files=all').strip(): raise ValueError('dirty S120')
    if git(ROOT,'rev-parse',BASE+'^{commit}').decode().strip()!=BASE: raise ValueError('missing FC baseline')
    if out.exists() or any(out.is_relative_to(p) for p in (system,ROOT)): raise ValueError('new output outside source checkouts required')
    out.mkdir(parents=True)
    ref=out/'source'; board=out/'fc-source'
    extract(system,S,['drivers/soc/virt','userland/virt','pins/krunkit.lock.toml','tools/build-support/krunkit.py',
                      'LICENSE','NOTICE','LICENSES','boot/darwin/ErhaiMemoryFdt.c'],ref)
    lines=tomllib.loads((ref/'pins/krunkit.lock.toml').read_text())
    pins={k:lines[k]['commit'] for k in ('krunkit','libkrun','edk2')}
    if pins!={'krunkit':'5e227fa884ee16762695e7581123ce8d502d80a5','libkrun':'c4d283c233bc0ae1993c289ec2a1b4da2242f1f8','edk2':'13e8adac8a83141b51375c799996946082e1eb43'}: raise ValueError('component pin mismatch')
    # No donor board DTB/reserved map and no device bytes. Use the embedded loader from OUR pinned baseline.
    top='y700-macos/boot/darwin/'
    names=['DarwinBundle.c','DarwinBundle.h','DarwinLoader.c','DarwinLoader.inf','ErhaiMemoryFdt.h','ErhaiMemoryFdt.c','Handoff.h','MemoryHandoff.inc']
    extract(ROOT,BASE,[top+n for n in names]+['LICENSE','NOTICE','LICENSES/LicenseRef-MITNC-1.1.txt'],board)
    boot=board/top
    source=(ref/'boot/darwin/ErhaiMemoryFdt.c').read_text()
    blocks=[pick(source,'#define EM_MAX_TEMP','#define EM_LOW_LIMIT'),
            pick(source,'static em_u32 em_be32','static em_u64 em_be64'),
            pick(source,'static int em_streq','static int em_is_region_prop'),
            pick(source,'static int em_status_is_okay','static int em_is_memory_device_type'),
            pick(source,'struct em_fdt {','int em_parse_fdt('),
            pick(source,'static int em_list_has','struct em_find_frame {')]
    (boot/'FcRmReader.c').write_text('// SPDX-License-Identifier: BSD-2-Clause-Patent\n// Iterator selected unchanged from S120 ErhaiMemoryFdt.c; see source/NOTICE.\n#include "ErhaiMemoryFdt.h"\n'+'\n'.join(blocks)+'\n#include "FcRmLookup.inc"\n')
    shutil.copyfile(HERE/'FcRmLookup.inc',boot/'FcRmLookup.inc')
    replace(boot/'DarwinLoader.inf','  ErhaiMemoryFdt.c\n','  ErhaiMemoryFdt.c\n  FcRmReader.c\n')
    # Replace a stale value by canonical zero capabilities when this boot cannot advertise the service.
    # A failed write in this opt-in overlay takes the original checked ADT error path.
    replace(boot/'DarwinBundle.c','#ifndef DARWIN_IDENTITY_HOST_TEST\nEFI_STATUS DarwinPingWatchdog','''extern int fc_live_rm(const void *, __SIZE_TYPE__, unsigned char [40]);
BOOLEAN fc_adt_update_rm(const void *fdt, UINTN flen, UINT8 *tree, UINTN *len, UINTN cap)
{
    UINT8 rm[40] = {0};
    (void)fc_live_rm(fdt, flen, rm);
    return darwin_adt_set_chosen_property(tree, len, cap, "fc-gunyah-rm-v1", rm, sizeof rm);
}

#ifndef DARWIN_IDENTITY_HOST_TEST
EFI_STATUS DarwinPingWatchdog''')
    replace(boot/'DarwinBundle.h','// Inserts or replaces a property on ADT root','BOOLEAN fc_adt_update_rm(const void *, UINTN, UINT8 *, UINTN *, UINTN);\n\n// Inserts or replaces a property on ADT root')
    replace(boot/'DarwinLoader.c','(const UINT8 *)outside_runs, sizeof(outside_runs))) {','(const UINT8 *)outside_runs, sizeof(outside_runs)) ||\n        !fc_adt_update_rm(mHandoff->fdt, EM_MAX_FDT_SIZE, tree, &tree_bytes, tree_cap)) {')
    drv=ref/'drivers/soc/virt'; km=drv/'GunyahMachine.cpp'; service=drv/'Sm8750Gunyah.cpp'
    shutil.copyfile(HERE/'FcGuest.h',drv/'FcGuest.h')
    replace(km,'#include "Sm8750GunyahClient.h"','#include "Sm8750GunyahClient.h"\n#include "FcGuest.h"')
    replace(km,'namespace gunyah {','namespace gunyah {\n\nstatic fcvirt::Ledger fcLedger{};')
    replace(drv/'GunyahMachine.h','  uint64_t bytes;','  uint64_t bytes, fcCharge;')
    replace(km,'  bytes = size;','''  IOLockLock(rm.state);
  const bool admitted = fcLedger.charge(fcvirt::approvedFcBudget, size, fcCharge);
  IOLockUnlock(rm.state);
  if (!admitted) return kIOReturnNoResources;
  bytes = size;''')
    replace(km,'  if (runs) IODelete(runs, MemEntry, room);','''  if (runs) IODelete(runs, MemEntry, room);
  if (fcCharge) {
    IOLockLock(rm.state);
    (void)fcLedger.finish(fcCharge, !handed);
    IOLockUnlock(rm.state);
  }''')
    replace(service,'#include "Sm8750GunyahClient.h"','#include "Sm8750GunyahClient.h"\n#include "FcGuest.h"')
    replace(service,'  if (!IOService::start(provider)) return false;','''  // Inert on FC: no vetted board memory budget / live acceptance yet. Before any hypercall or device registration.
  if (!fcvirt::approvedFcBudget) return false;
  if (!IOService::start(provider)) return false;''')
    replace(service,'copyProperty("gunyah-resource-manager")','copyProperty("fc-gunyah-rm-v1")')
    replace(service,'  const Registers id = hvc(kHypIdentify);','''  Queues checked{};
  if (!data || !checked.decode(static_cast<const uint8_t *>(data->getBytesNoCopy()), data->getLength())) {
    OSSafeReleaseNULL(property);
    OSSafeReleaseNULL(chosen);
    return false;
  }
  const Registers id = hvc(kHypIdentify);''')
    replace(service,'      e = {uint64_t(r.x[1] == kMmioRead ? kSm8750GunyahEventRead : kSm8750GunyahEventWrite), r.x[2], r.x[3], r.x[4]};','      if (!fcvirt::mapIo(r.x[1], r.x[2], r.x[3], r.x[4], e)) rc = kIOReturnBadArgument;')
    # Board power/idle, XNU wire pressure, IOKit entitlement and RM ownership are unchanged.
    for path,want in [(service,'IOUserClient::copyClientEntitlement(task, "com.apple.security.hypervisor")'),
                      (service,'sm8750power::join(this)'),(km,'mach_vm_wire_level_monitor('),(km,'if (entry && !handed)'),
                      (service,'while (running) IOLockSleep(')]:
        if want not in path.read_text(): raise ValueError('missing production safeguard '+want)
    return ref,boot,pins
def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('mode',choices=['stage','host','stack'])
    p.add_argument('--system',required=True,type=Path); p.add_argument('--out',required=True,type=Path)
    for name in ('krunkit','libkrun','edk2'):
        p.add_argument('--'+name,type=Path,help='pin-bearing local source repository for stack mode')
    a=p.parse_args()
    if a.mode=='stack' and not all((a.krunkit,a.libkrun,a.edk2)): p.error('stack requires --krunkit --libkrun --edk2')
    out=a.out.resolve(); s=a.system.resolve()
    if a.mode=='stack' and any(out.is_relative_to(getattr(a,n).resolve()) for n in ('krunkit','libkrun','edk2')): p.error('output must be outside dependency repos')
    ref,boot,pins=stage(s,out)
    inventory={str(f.relative_to(out)):sha(f) for d in [out/'source',out/'fc-source'] for f in sorted(d.rglob('*')) if f.is_file()}
    r={'component_pins':pins,'fc_source_base':BASE,'system':S,'system_tree':git(s,'rev-parse',S+'^{tree}').decode().strip(),
       'mode':a.mode,'approved_guest_bytes':0,'physical_guest':'BLOCKED','sdk_target':'BLOCKED','artifact':'source-only',
       'source_manifest':inventory,
       'tested_commit':git(ROOT,'rev-parse','HEAD').decode().strip(),
       'tested_tree':git(ROOT,'rev-parse','HEAD^{tree}').decode().strip(),
       'working_tree_clean':not git(ROOT,'status','--porcelain','--untracked-files=all').strip(),
       'module_sources':{f.name:sha(f) for f in sorted(HERE.iterdir()) if f.suffix in {'.py','.cpp','.h','.inc'}}}
    if a.mode=='stack':
        from stack import verify
        r['stack']=verify(ref,{n:getattr(a,n).resolve() for n in pins},pins,out)
    if a.mode=='host':
        from host_tests import run
        r.update(run(ref,boot,out))
    (out/'receipt.json').write_text(json.dumps(r,indent=2,sort_keys=True)+'\n')
    result=(str(len(r['cases']))+' host checks' if 'cases' in r else str(r['stack']['patches_applied'])+' dependency patches verified' if 'stack' in r else 'source overlay only')
    print('FC Gunyah '+a.mode+': '+result+'; target/hardware BLOCKED')
if __name__=='__main__': main()
