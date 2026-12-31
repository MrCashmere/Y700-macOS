# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Reproduce 1.2 FC H4 source from the established 1.1 board; no UART, radio or target."""
import argparse,hashlib,importlib.util,json,os,re,shlex,shutil,subprocess as sp,sys
from pathlib import Path
HERE=Path(__file__).resolve().parent; ROOT=HERE.parents[2]; OLD=HERE.parents[1]/'v110/radio'
LOCK=json.loads((HERE/'source-lock.json').read_text())
# These are deliberately wrong, isolated state-accounting variants, NOT counted as real bugs or added to staged output.
CONTROLS={
 'random-offered':('    if (opcode == 0x043du && plen == 59u) {','    if (opcode == 0x2005u && plen == 6u) randomAddressSet = true;\n    else if (opcode == 0x043du && plen == 59u) {',840,81),
 'rejection-not-retired':('    if (!randomAddressPending) return;','    if (status || !randomAddressPending) return;',790,79),
 'close-drops-real-reply':('filterRxByte(rxFramer, scanFlush[i], this);','filterRxByte(rxFramer, scanFlush[i]);',70,7),
 'reset-while-offered':('    if (opcode == 0x043du && plen == 59u) {','    if (opcode == 0x0c03u && plen == 0u) resetControllerState();\n    else if (opcode == 0x043du && plen == 59u) {',50,3),
}
def case_breakdown(lines):
 names=[]
 for line in lines.splitlines():
  m=re.fullmatch(r'(\S+) line \d+ mismatch',line)
  if not m:raise ValueError('not an ordinary fixture mismatch: '+line[:160])
  names.append(m[1])
 return {'differences':len(names),'scenarios':len(set(names)),'by_family':{g:sum(n.startswith(g+'/') for n in names) for g in sorted({n.split('/')[0] for n in names})}}

def digest(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def git(*args):
 return sp.check_output(['git','--no-replace-objects','-C',ROOT,*args],env={**os.environ,'GIT_NO_LAZY_FETCH':'1','GIT_ALLOW_PROTOCOL':''}).decode().strip()
def previous():
 spec=importlib.util.spec_from_file_location('radio110_fixed',OLD/'run.py');mod=importlib.util.module_from_spec(spec);spec.loader.exec_module(mod);return mod
def manifest(p):
 if any(q.is_symlink() for q in p.rglob('*')):raise ValueError('unexpected source symlink')
 return {q.relative_to(p).as_posix():digest(q) for q in p.rglob('*') if q.is_file()}
def apply(p,patch):
 sp.run(['git','apply','--no-index','--whitespace=error',patch],cwd=p,env={**os.environ,'GIT_CEILING_DIRECTORIES':str(p.parent),'GIT_ALLOW_PROTOCOL':''},check=True)
def old_stage(out):
 v=previous()
 # Every archived object must already exist; never fetch whatever a test requests.
 keys=('GIT_NO_LAZY_FETCH','GIT_ALLOW_PROTOCOL')
 saved={k:os.environ.get(k) for k in keys}
 try:
  os.environ.update(GIT_NO_LAZY_FETCH='1',GIT_ALLOW_PROTOCOL='')
  bt=v.fc_radio.stage(ROOT,out)
 finally:
  for k,value in saved.items():
   if value is None:os.environ.pop(k,None)
   else:os.environ[k]=value
 v.validate(bt,0);apply(bt,OLD/'fc-scan.patch');v.validate(bt,1)
 if manifest(bt)!=LOCK['before_files']:raise ValueError('unknown prior FC Bluetooth tree')
 return bt
def stage_fc(out,baseline=None):
 if digest(HERE/'fc-address.patch')!=LOCK['patch_sha256']:raise ValueError('unknown FC patch')
 if baseline is None:bt=old_stage(out)
 else:
  if manifest(baseline)!=LOCK['before_files']:raise ValueError('invalid previous FC tree')
  export=baseline.parents[3];shutil.copytree(export,out);bt=out/previous().SOURCE
  if manifest(bt)!=LOCK['before_files']:raise ValueError('copy mismatch')
 apply(bt,HERE/'fc-address.patch')
 if manifest(bt)!=LOCK['after_files']:raise ValueError('wrong staged FC Bluetooth tree')
 return bt
def cmd(a,env,log):
 with log.open('ab') as f:
  f.write(('$ '+shlex.join(map(str,a))+'\n').encode());f.flush();sp.run(a,env=env,check=True,stdout=f,stderr=sp.STDOUT,timeout=400)
def run(out):
 out=out.resolve()
 if out.exists() or out.is_relative_to(ROOT):raise ValueError('new output outside sources required')
 rev=git('rev-parse','HEAD');tree=git('rev-parse','HEAD^{tree}')
 if git('status','--porcelain','--untracked-files=all'):raise ValueError('need clean audited source')
 env={**os.environ,'PYTHONDONTWRITEBYTECODE':'1','GIT_NO_LAZY_FETCH':'1','GIT_ALLOW_PROTOCOL':''}
 if env.get('GITHUB_ACTIONS')=='true' and (env.get('ASAN_OPTIONS')!='detect_leaks=1:halt_on_error=1' or env.get('UBSAN_OPTIONS')!='halt_on_error=1' or env.get('LSAN_OPTIONS')):raise ValueError('hosted sanitizer policy changed')
 out.mkdir(parents=True);before=old_stage(out/'baseline');after=stage_fc(out/'source',before)
 build=out/'build';build.mkdir();log=out/'build.log';r=after.parents[2]
 cmd([sys.executable,'-B',r/'drivers/soc/wifi/board-header.py',r/'boards/erhai/board.toml',build/'ErhaiWifiBoard.h'],env,log)
 result={}
 def check(name,bt,src,marker=None,negative=0,lang='c++20'):
  exe=build/name;flags=['-std='+lang,'-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all']
  if sys.platform.startswith('linux'):flags+=['-no-pie']
  if src.name=='bt_bringup_host.cpp':flags+=['-I',bt.parents[1]/'common/rpmh','-I',bt.parents[1]/'common/include']
  cmd([env.get('CXX','g++'),*flags,'-I',build,'-I',bt,'-I',bt/'tests',src,'-o',exe],env,log)
  stdout=out/f'{name}.stdout.log';stderr=out/f'{name}.stderr.log'
  try:p=sp.run([exe],env=env,capture_output=True,text=True,timeout=120)
  except sp.TimeoutExpired as e:
   stdout.write_bytes(e.stdout or b'');stderr.write_bytes(e.stderr or b'');raise ValueError(name+' timed out (not a pass)') from e
  stdout.write_text(p.stdout);stderr.write_text(p.stderr)
  if p.returncode!=negative or any(q in p.stdout+p.stderr for q in ('AddressSanitizer','LeakSanitizer','runtime error:','Assertion failed')) or (marker and p.stdout.strip()!=marker):raise ValueError('failed '+name+': '+p.stdout[-260:]+p.stderr[-260:])
  result[name]={'status':'EXPECTED REJECTION' if negative else 'PASS','exit':p.returncode,'stdout_sha256':digest(stdout),'stderr_sha256':digest(stderr),'summary':p.stdout.strip().splitlines()[-1] if p.stdout.strip() else ''}
  if src.name=='address-replay.cpp':
   result[name]['counterexamples']=case_breakdown(p.stderr)
  print(name,result[name]['status'],result[name]['summary'],flush=True)
 check('actual-fc-previous',before,HERE/'address-replay.cpp','FC H4 random address replay cases=217 checks=7722 differences=890',1)
 check('actual-fc-candidate',after,HERE/'address-replay.cpp','FC H4 random address replay cases=217 checks=7722 differences=0')
 if result['actual-fc-previous']['counterexamples']['scenarios']!=84 or result['actual-fc-candidate']['counterexamples']['differences']!=0:raise ValueError('wrong real baseline difference inventory')
 for name,(a,b,errors,scenarios) in CONTROLS.items():
  d=out/'test-controls'/name;d.parent.mkdir(exist_ok=True);shutil.copytree(after.parents[3],d);m=d/previous().SOURCE
  h=m/'ErhaiBtHciShim.h';source=h.read_text()
  if source.count(a)!=1:raise ValueError('unrecognized isolated control')
  h.write_text(source.replace(a,b))
  check(name,m,HERE/'address-replay.cpp',f'FC H4 random address replay cases=217 checks=7722 differences={errors}',1)
  if result[name]['counterexamples']['scenarios']!=scenarios or result[name]['counterexamples']['differences']!=errors:raise ValueError('wrong isolated control outcome')
 check('preserved-fc-direct-scan',after,OLD/'scan-replay.cpp','FC H4 direct scan cases=198 checks=3134 mismatches=0')
 source=(after/'Sm8750Bluetooth.cpp').read_text();begin='      const bool drainPending =';end='(rxNow && gB.port.rawHave < gB.port.rawCap));'
 if source.count(begin)!=1 or source.count(end)!=1:raise ValueError('worker drift')
 (build/'worker.inc').write_text(source[source.index(begin):source.index(end)+len(end)]+'\n')
 check('preserved-fc-worker',after,OLD/'worker-replay.cpp','FC H4 actual worker cases=8 checks=72 mismatches=0')
 for name in ('hci_shim','h4_att_mtu_replay','h4_decoder_replay','uart_irq','nvm','sleep_resume_host','bt_host','bt_bringup_host'):
  check(name,after,after/'tests'/f'{name}.cpp',lang='c++20' if name in ('sleep_resume_host','bt_host','bt_bringup_host') else 'c++17')
 if git('rev-parse','HEAD')!=rev or git('status','--porcelain','--untracked-files=all'):raise ValueError('source changed')
 receipt={'status':'PASS','commit':rev,'tree':tree,'fc_source':'1.1 generated + selected S120-compatible patch','upstream':LOCK['reference_commit'],'patch':LOCK['patch_sha256'],'before':LOCK['changed'],'new_scenarios':217,'checks':7722,'old_mismatches':890,'candidate_mismatches':0,'asan_options':env.get('ASAN_OPTIONS','default'),'hardware':'NOT RUN','target':'NOT BUILT','build_log_sha256':digest(log),'tests':result}
 (out/'bluetooth.json').write_text(json.dumps(receipt,indent=2,sort_keys=True)+'\n')
 return receipt
def main():
 ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('--out',required=True,type=Path);a=ap.parse_args()
 if a.out.is_symlink():ap.error('direct output required')
 run(a.out)
if __name__=='__main__':main()
