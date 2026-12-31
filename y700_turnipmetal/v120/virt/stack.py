# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Verify actual applies to pinned user-space/firmware sources, not a target build."""
import os, plistlib, re, shutil, subprocess as sp, tomllib
from pathlib import Path
from run import git,sha,ENV,extract
def verify(ref,repos,pins,out):
    roots=out/'stack';roots.mkdir();results={}; guest=ref/'userland/virt'
    for name,repo in repos.items():
        pin=pins[name]
        if git(repo,'rev-parse',pin+'^{commit}').decode().strip()!=pin:raise ValueError('missing '+name+' pin')
        work=roots/name;series=sorted((guest/'patches'/name).glob('*.patch'))
        expected={'krunkit':0,'libkrun':5,'edk2':3}[name]
        if len(series)!=expected: raise ValueError('patch series drift '+name)
        # Original before-files only. New files marked /dev/null are created by git apply.
        old=set()
        if name=='krunkit':old.update(('Cargo.toml','Cargo.lock','krunkit.entitlements'))
        for p in series:
            for line in p.read_bytes().splitlines():
                if line.startswith(b'--- a/'):old.add(line[6:].decode())
        old=[k for k in sorted(old) if git(repo,'ls-tree',pin,'--',k)]
        extract(repo,pin,old,work)
        for patch in series:
            sp.run(['git','apply','--no-index','--whitespace=nowarn',str(patch)],cwd=work,
                   env={**ENV,'GIT_CEILING_DIRECTORIES':str(roots)},check=True)
        results[name]={'commit':pin,'patches':[p.name for p in series],'selected_source_hashes':{str(f.relative_to(work)):sha(f) for f in sorted(work.rglob('*')) if f.is_file()}}
    lib,edk,kit=(roots/n for n in ('libkrun','edk2','krunkit'))
    dsc=(edk/'ArmVirtPkg/ArmVirtKrun.dsc').read_text()
    fdf=(edk/'ArmVirtPkg/ArmVirtKrun.fdf').read_text()
    layout=(lib/'src/arch/src/aarch64/layout.rs').read_text()
    def val(text,pat):
        found=re.findall(pat,text)
        if len(found)!=1:raise ValueError('expected one binding '+pat)
        return int(found[0].replace('_',''),16)
    dbase=val(dsc,r'gArmTokenSpaceGuid\.PcdSystemMemoryBase\|(0x[0-9a-fA-F]+)')
    dtbase=val(dsc,r'gArmVirtTokenSpaceGuid\.PcdDeviceTreeInitialBaseAddress\|(0x[0-9a-fA-F]+)')
    fbase=val(fdf,r'BaseAddress\s*=\s*(0x[0-9a-fA-F]+)\|gArmTokenSpaceGuid.PcdFdBaseAddress')
    def const(k):return val(layout,r'#\[cfg\(feature = "gunyah"\)\]\n(?:/{3}[^\n]*\n)?pub const '+k+r': u64 = (0x[0-9a-fA-F_]+);')
    if dbase!=dtbase or dbase!=const('DRAM_MEM_START_EFI') or fbase!=const('FIRMWARE_START'):
        raise ValueError('guest firmware and user-space layout disagree')
    # Compare the actual patched code's assigned limits to the driver's public contract.
    irqlo=int(re.search(r'pub const IRQ_BASE: u32 = (\d+);',layout)[1])
    irqhi=int(re.search(r'#\[cfg\(feature = "gunyah"\)\]\npub const IRQ_MAX: u32 = (\d+);',layout)[1])
    k=(ref/'drivers/soc/virt/GunyahMachine.h').read_text()
    bells=int(re.search(r'kBells = (\d+);',k)[1])
    if irqhi-irqlo+1!=bells:raise ValueError('doorbell range mismatch')
    plist=plistlib.loads((kit/'krunkit.entitlements').read_bytes())
    if plist.get('com.apple.security.hypervisor') is not True:raise ValueError('source manifest lacks required entitlement')
    lock=tomllib.loads((lib/'Cargo.lock').read_text())['package']
    if [x['version'] for x in lock if x['name']=='gunyah']!=['1.0.0']:raise ValueError('lock lacks expected Gunyah crate')
    return {'projects':results,'patches_applied':8,'guest_ram_base':dbase,'guest_firmware_base':fbase,'bells':bells,
            'source_entitlement_declared':True,'target_entitlement_accepted':'NOT TESTED',
            'target_binaries_built':False,'patch_scope':'original affected blobs from three independent fixed commits only'}
