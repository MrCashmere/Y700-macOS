# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Bind each independent FC module receipt to this exact clean Git tree, hardware still not run."""
import argparse,hashlib,json,os,subprocess as sp
from pathlib import Path
ROOT=Path(__file__).resolve().parents[2];S='f54fbf6c57a8a744725562eb211d82712d6c9869';G='13d1782c909ceb9c2be45ab45d6e3fd8f5826193'
def sha(p):
 if p.is_symlink() or not p.is_file():raise ValueError('not a regular receipt file: '+str(p))
 return hashlib.sha256(p.read_bytes()).hexdigest()
def must(v,message):
 if not v:raise ValueError(message)
def git(*args):
 return sp.check_output(['git','--no-replace-objects','-C',ROOT,*args],env={**os.environ,'GIT_NO_LAZY_FETCH':'1','GIT_ALLOW_PROTOCOL':''}).decode().strip()
def host_asan(value,hosted):
 must(value==('detect_leaks=1:halt_on_error=1' if hosted else 'detect_leaks=0:halt_on_error=1') or (not hosted and value=='detect_leaks=1:halt_on_error=1'),'unexpected sanitizer state')
def verify(p,kind,rev,tree,hosted):
 src=p/('bluetooth.json' if kind=='bluetooth' else 'receipt.json');d=json.loads(src.read_bytes());result={'receipt_sha256':sha(src)}
 if kind=='bluetooth':
  must(d['commit']==rev and d['tree']==tree and d['status']=='PASS','radio source/result wrong')
  host_asan(d['asan_options'],hosted)
  must(d['hardware']=='NOT RUN' and d['target']=='NOT BUILT' and d['new_scenarios']==217 and d['checks']==7722 and d['old_mismatches']==890 and d['candidate_mismatches']==0,'radio regression totals wrong')
  must(len(d['tests'])==16 and sum(x['status']=='PASS' for x in d['tests'].values())==11 and sum(x['status']=='EXPECTED REJECTION' for x in d['tests'].values())==5,'radio lane count wrong')
  for name,e in d['tests'].items():
   must(e['exit']==int(e['status']=='EXPECTED REJECTION'),'radio exit mismatch')
   for k in ('stdout','stderr'):must(e[k+'_sha256']==sha(p/f'{name}.{k}.log'),'radio log mismatch')
  must(d['build_log_sha256']==sha(p/'build.log'),'radio build log mismatch')
  result.update(scenarios=217,assertions=7722,previous_differences=890,new_differences=0)
 elif kind=='virt':
  must(d['tested_commit']==rev and d['tested_tree']==tree and d['working_tree_clean'],'virt same-tree verifier')
  must(d['system']==S and d['mode']=='host' and len(d['cases'])==len(set(d['cases']))==35 and d['asan'] and d['ubsan'] and (d['lsan'] or not hosted),'virt host cases or sanitizers wrong')
  must(d['approved_guest_bytes']==0 and d['physical_guest']=='BLOCKED' and d['sdk_target']=='BLOCKED' and not d['driver_target_built'] and d['true_guest_io_or_dma']=='NOT RUN','virt activation must remain blocked')
  result.update(host_cases=35,approved_guest_bytes=0,lsan=d['lsan'])
 elif kind=='gpu':
  must(d['local_source_commit']==rev and d['local_tracked_source_clean'] and d['system']==S and d['graphics']==G,'GPU source pair mismatch')
  must(d['target_activation']=='BLOCKED' and d['status']=='HOST_SOURCE_PASS' and d['reserve_mib']==1536 and not d['registered_defaults_changed'] and d['observation_object'] is None,'GPU qualification wrong')
  host_asan(d['sanitizer_env']['ASAN_OPTIONS'],hosted)
  must(len(d['arm64e_unlinked_only'])==5 and len(d['host_a830_g120_translation_units'])==7 and d['portable_page_table_regression']=='PASS','GPU host/ABI coverage incomplete')
  must('18 traces' in d['actual_ring_on_host'] and 'no register IO' in d['actual_ring_on_host'] and d['source_ledger_sha256']==sha(p/'source-files.json'),'GPU ring/ledger evidence wrong')
  for name,obj in d['arm64e_unlinked_only'].items():must(obj['object_sha256']==sha(p/'arm64e-objects'/name),'GPU leaf object mismatch')
  result.update(ring_trace=d['actual_ring_on_host'],unlinked_arm64e_leaves=5,hardware='BLOCKED',reserve_mib=1536)
 elif kind=='hidpi':
  must(d['tested_commit']==rev and d['tested_tree']==tree and d['linear_pixel_checks']==15667200,'HiDPI source or counts wrong')
  host_asan(d['asan_options'],hosted)
  must(d['physical_gpu']=='NOT RUN' and d['physical_dp']=='NOT RUN' and d['apple_target_link']=='BLOCKED' and d['capability'].startswith('not advertised'),'HiDPI target status wrong')
  must(len(d['tests'])==11,'HiDPI gate count wrong')
  must(d.get('transitive_header_mutation')=='REJECTED_BEFORE_OUTPUT','HiDPI whole-tree mutation control missing')
  for name,e in d['tests'].items():must(e['exit']==0 and e['sha256']==sha(p/(name+'.log')),'HiDPI log changed')
  result.update(pixels=15667200,physical_dp='NOT RUN')
 return result
def main():
 a=argparse.ArgumentParser(description=__doc__)
 for k in ('bluetooth','virt','gpu','hidpi'):a.add_argument('--'+k,type=Path)
 a.add_argument('--hosted',action='store_true');a.add_argument('--out',type=Path,required=True)
 v=a.parse_args();o=v.out.resolve()
 must(not o.exists() and not v.out.is_symlink() and not o.is_relative_to(ROOT),'new external receipt path only')
 if os.environ.get('GITHUB_ACTIONS')=='true':must(v.hosted,'hosted verification must check LSan')
 rev=git('rev-parse','HEAD');tree=git('rev-parse','HEAD^{tree}');must(not git('status','--porcelain','--untracked-files=all'),'dirty source')
 results={}
 for kind in ('bluetooth','virt','gpu','hidpi'):
  if getattr(v,kind):results[kind]=verify(getattr(v,kind).resolve(),kind,rev,tree,v.hosted)
 must(bool(results),'need at least one actual module receipt')
 must(git('rev-parse','HEAD')==rev and not git('status','--porcelain','--untracked-files=all'),'source changed')
 o.write_text(json.dumps({'commit':rev,'tree':tree,'hosted_lsan_required':v.hosted,'modules':results,'physical_device':'NOT RUN','target':'BLOCKED'},indent=2,sort_keys=True)+'\n')
 print('Verified exact source and unchanged target guard for '+', '.join(results))
if __name__=='__main__':main()
