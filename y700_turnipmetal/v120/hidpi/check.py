# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Offline host verification. Does not provision dependencies or access a device."""
import argparse,hashlib,json,os,shutil,subprocess as sp,sys,tempfile
from pathlib import Path
import stage
HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[2]
def inject(src,a,b):return stage.one(src,a,b)
def main():
    ap=argparse.ArgumentParser(description=__doc__)
    group=ap.add_mutually_exclusive_group(required=True)
    group.add_argument('--display-stage',type=Path,help='dp/ directory from a completed v110 display stage')
    group.add_argument('--inputs',type=Path,help='prepared Linux host inputs (uses only the five display pins)')
    ap.add_argument('--out',type=Path,required=True)
    a=ap.parse_args(); o=a.out.resolve(); inputs=(a.inputs or a.display_stage).resolve()
    if a.out.is_symlink() or o.exists() or any(o.is_relative_to(p) for p in (inputs,ROOT)):ap.error('new external output required')
    o.mkdir(parents=True)
    env={**os.environ,'PYTHONDONTWRITEBYTECODE':'1','GIT_ALLOW_PROTOCOL':'','GIT_NO_LAZY_FETCH':'1'}
    env.update(Y700_HOST_CXX=env.get('CXX','g++'),Y700_HOST_CC=env.get('CC','gcc'))
    if env.get('GITHUB_ACTIONS')=='true' and (env.get('ASAN_OPTIONS')!='detect_leaks=1:halt_on_error=1' or env.get('UBSAN_OPTIONS')!='halt_on_error=1' or env.get('LSAN_OPTIONS')):raise ValueError('hosted HiDPI requires ASan/UBSan/LSan unchanged')
    def git(*args):
        return sp.check_output(['git','--no-replace-objects','-C',ROOT,*args],env=env).decode().strip()
    rev=git('rev-parse','HEAD');tree=git('rev-parse','HEAD^{tree}')
    if git('status','--porcelain','--untracked-files=all'):raise ValueError('clean audited FC source required')
    flags=['-std=c++20','-O1','-g0','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all','-fno-pie','-no-pie','-DY700_TURNIP_DP']
    logs={}
    def cmd(name,args,expect=0):
        p=sp.run(args,stdout=sp.PIPE,stderr=sp.STDOUT,env=env)
        (o/(name+'.log')).write_bytes(p.stdout)
        if p.returncode!=expect or any(x in p.stdout for x in (b'runtime error:',b'ERROR: AddressSanitizer',b'ERROR: LeakSanitizer')):
            raise RuntimeError(name+': '+str(p.returncode)+'\n'+p.stdout.decode(errors='replace')[-3000:])
        logs[name]={'sha256':hashlib.sha256(p.stdout).hexdigest(),'exit':p.returncode}
        if p.stdout:print(name+': '+p.stdout.decode(errors='replace').strip().splitlines()[-1],flush=True)
        return p.stdout
    base=inputs
    if a.inputs:
        args=[sys.executable,'-B',ROOT/'y700_turnipmetal/v110/display.py']
        for name in ('system101','graphics101','system110','legacy','elden'):args+=['--'+name,inputs/name]
        cmd('base-stage',args+['--out',o/'base'])
        base=o/'base/dp'
    work=o/'dp'; changed=stage.stage(base,work)
    # The approved digest still refuses changes outside the four anchor files.
    # Test on a disposable copy, never on the verified production input.
    altered=Path('drivers/soc/display/Sm8750Dpu/DpuFlip.h')
    with tempfile.TemporaryDirectory(prefix='tm130-hidpi-inventory-',dir=o) as temp:
        bad=Path(temp)/'input'; dest=Path(temp)/'output'
        shutil.copytree(base,bad,symlinks=True)
        if any(p.is_symlink() for p in bad.rglob('*')):raise ValueError('links in isolated inventory probe')
        (bad/altered).write_bytes((bad/altered).read_bytes()+b'\n')
        try:stage.stage(bad,dest)
        except ValueError as exc:
            if str(exc)!='FC DP subtree or tests differ from isolated baseline' or dest.exists():raise
        else:raise ValueError('whole-tree DPU inventory mutation was accepted')
    print('PASS 129-file HiDPI inventory rejects a mutated transitive DPU header before output',flush=True)
    common=ROOT/'y700-macos/drivers'
    g=work/stage.G.parent; d=work/stage.D
    inc=[o,HERE,ROOT/'y700_turnipmetal',d,g,work,common/'common/include',common/'soc/usb/Sm8750Dwc3',
         ROOT/'y700_usb3/coexist',ROOT/'y700_usb3',ROOT/'y700_usb3/dp_audio',ROOT/'y700_dp']
    args=[env['Y700_HOST_CXX'],*flags,*[x for p in inc for x in ('-I',p)]]
    fc=HERE.parent/'FcDesktop.h'
    if stage.sha(fc)!='16392a2b90296dfb6f595355326d3322b9f4eb409d4f00a649764601ba69f301' or stage.sha(g/'DpExt.h')!=stage.sha(ROOT/'y700_turnipmetal/DpExtTm03.h'):raise ValueError('unexpected catalog ABI')
    (o/'FramePlan.h').write_text(inject(fc.read_text(),'#include "../DpExtTm03.h"','#include "DpExt.h"'))
    cmd('build-pixels',[*args,HERE/'pixels.cpp','-o',o/'pixels'])
    cmd('pixels',[o/'pixels'])
    hp=(d/'tests/dp_d0_host.cpp').read_text()
    hp=inject(hp,'  CHECK(port.status() != Hotplug::Active);','  CHECK(port.status() != Hotplug::Active);\n  CHECK(port.preferredId()==0);')
    hp=inject(hp,'  CHECK(port.modes().count == 4);', '  CHECK(port.modes().count == 4);\n  CHECK(port.preferredId()==0); // 533.25 MHz preferred is absent on narrow link; different 4K is not the same timing.')
    hp=inject(hp,'  CHECK(sink.starts == 9 && sink.teardowns == 9 && sink.attempt == sink.script.size());','''  CHECK(sink.starts == 9 && sink.teardowns == 9 && sink.attempt == sink.script.size());
  for (unsigned i=0;i<2;i++) {
    const auto native=i?k1440p60:k4k60Rb;
    auto wire=multiBlockEdid();
    const auto descriptor=wireDtd(native); std::copy_n(descriptor.begin(),18,wire.begin()+54);seal(wire.data());
    sink.edid=wire;sink.script.push_back({{kDpHbr2Khz,4}});
    CHECK(port.hpd(sink,true,false,4)==Hotplug::Active);
    CHECK(port.modes().modes[0].horizontal.active==1920);
    CHECK(port.preferredId()>1000);
    CHECK(port.modes().modes[port.preferredId()-1000].pixelHz==native.pixelKhz*1000);
    CHECK(port.hpd(sink,false,false,0)==Hotplug::Disconnected && !port.preferredId());
  }
  std::puts("PASS trained preferred: QHD, UHD, recovery-first, missing exact timing, detach");''')
    hp=inject(hp,'int main()\n{','#include "edid-pixels.inc"\nint main()\n{\n  fcTrainedChoice();')
    (o/'hot.cpp').write_text(hp)
    cmd('build-hotplug',[*args,o/'hot.cpp','-o',o/'hot'])
    cmd('hotplug',[o/'hot'])
    rpc=(work/stage.S).read_text();start=rpc.index('        const bool prefer=name')
    rpc=rpc[start:rpc.index('        if (name && name->isEqualTo("Y700DpFramebuffer"))',start)]
    (o/'read.inc').write_text(rpc)
    cmd('build-rpc',[*args,HERE/'rpc.cpp','-o',o/'rpc']);cmd('rpc',[o/'rpc'])
    # Compile the ACTUAL old and new terminal branch in an identical frame-loop
    # harness. Genuine producer decision; no real surface mapping, clock or MMIO.
    for name,path in [('old',base/stage.G),('new',work/stage.G)]:
        src=path.read_text(); start=src.index('    if (base && y700Image(base).tiled()) {',src.index('const bool scaled = base && !gopscale::identity'))
        (o/'refusal.inc').write_text(src[start:src.index('\n    }',start)+6])
        cmd('build-'+name,[*args,'-DOLD='+str(int(name=='old')),HERE/'retry.cpp','-o',o/name]);cmd('retry-'+name,[o/name])
    if git('rev-parse','HEAD')!=rev or git('status','--porcelain','--untracked-files=all'):raise ValueError('FC source changed during HiDPI gate')
    receipt={'transitive_header_mutation':'REJECTED_BEFORE_OUTPUT','tested_commit':rev,'tested_tree':tree,'changed':changed,'tests':logs,'linear_pixel_checks':15667200,'physical_gpu':'NOT RUN','physical_dp':'NOT RUN',
             'apple_target_link':'BLOCKED','source_hashes':{p.name:stage.sha(p) for p in sorted(HERE.iterdir()) if p.suffix in ('.h','.py','.cpp','.inc')},
             'capability':'not advertised to WindowServer; FC8 presentation backend not qualified','asan_options':env.get('ASAN_OPTIONS','default')}
    (o/'receipt.json').write_text(json.dumps(receipt,sort_keys=True,indent=2)+'\n');print('PASS external DP HiDPI host lane; physical display NOT RUN.')
if __name__=='__main__':main()
