# SPDX-License-Identifier: LicenseRef-MITNC-1.1
# This local verifier reads four exact hosted artifacts; it does not deploy or extract source binaries.
import argparse,collections,hashlib,json,pathlib,re,subprocess as sp,zipfile
H=pathlib.Path(__file__).resolve().parent
sha=lambda b:hashlib.sha256(b).hexdigest()
class Artifact:
 def __init__(self,p):
  self.p=p;self.z=zipfile.ZipFile(p);self.names=self.z.namelist()
  if len(self.names)!=len(set(self.names)):raise ValueError('duplicate archive entries')
 def read(self,n):
  i=self.z.getinfo(n)
  if i.is_dir() or i.file_size>40_000_000 or pathlib.PurePosixPath(n).is_absolute() or '..' in pathlib.PurePosixPath(n).parts:raise ValueError('unexpected result file')
  return self.z.read(i)
 def json(self,n):return json.loads(self.read(n))
 def digest(self):return sha(self.p.read_bytes())
def core(p,rev,tree):
 z=Artifact(p);base='run/' if 'run/verification.json' in z.names else '';read=lambda k:z.read(base+k);J=lambda k:json.loads(read(k))
 d=J('verification.json');n=J('native/native.json');a=J('air/air.json')
 assert d['stage_commit']==rev and d['tree']==tree and d['count']==500
 assert all(d[k]==n[k]==a[k] for k in ('stage_commit','tree','system','graphics','mesa'))
 assert d['system']=='f54fbf6c57a8a744725562eb211d82712d6c9869' and d['graphics']=='13d1782c909ceb9c2be45ab45d6e3fd8f5826193' and d['mesa']=='410402205e4a54f6b596f30afbfa48903b2a574b'
 assert a['llvm']=='21.1.8' and n['count']==229 and a['count']==271 and n['asan_options']=='detect_leaks=1:halt_on_error=1'
 for k,g in (('native_sha256','native'),('air_sha256','air')):assert d[k]==sha(read(g+'/'+g+'.json')) and (n if g=='native' else a)['build_log_sha256']==sha(read(g+'/build.log'))
 rows=d['rows'];assert rows==n['rounds']+a['rounds'] and len({r['name'] for r in rows})==500 and [r['round'] for r in rows]==list(range(511,1011))
 for r in rows:
  i=r['round'];g='native' if i<=739 else 'air';assert r['status']=='PASS' and (g=='air' or (not r['sanitizer'] and r['exit']==0))
  assert r['log_sha256']==sha(read(f'{g}/R{i}.log'))
 oldg=J('native/baseline-gop.json');oldd=J('native/baseline-desktop.json')
 assert len(oldg)==60 and len({x['profile_case'] for x in oldg})==60 and sum(x['differences']>0 for x in oldg)==18
 assert sorted(x['profile'] for x in oldd)==list(range(5)) and all(x['exit']==1 and len(x['differences'])==3 for x in oldd)
 v=z.json('virt/receipt.json');g=z.json('gpu/receipt.json');m=z.json('module-verification.json')
 assert m['commit']==rev and m['tree']==tree and m['hosted_lsan_required'] and set(m['modules'])=={'virt','gpu'} and m['target']=='BLOCKED'
 for k in ('virt','gpu'):assert m['modules'][k]['receipt_sha256']==sha(z.read(k+'/receipt.json'))
 assert v['tested_commit']==rev and v['tested_tree']==tree and v['working_tree_clean'] and v['asan'] and v['ubsan'] and v['lsan']
 assert len(v['cases'])==len(set(v['cases']))==35 and v['approved_guest_bytes']==0 and v['physical_guest']=='BLOCKED'
 assert g['local_source_commit']==rev and g['local_tracked_source_clean'] and g['status']=='HOST_SOURCE_PASS' and g['target_activation']=='BLOCKED' and g['reserve_mib']==1536
 assert len(g['host_a830_g120_translation_units'])==7 and len(g['arm64e_unlinked_only'])==5 and g['portable_page_table_regression']=='PASS'
 assert g['sanitizer_env']['ASAN_OPTIONS']=='detect_leaks=1:halt_on_error=1' and g['source_ledger_sha256']==sha(z.read('gpu/source-files.json'))
 assert '18 traces' in g['actual_ring_on_host'] and '6038' in g['actual_ring_on_host'] and 'no register IO' in g['actual_ring_on_host']
 return {'artifact_sha256':z.digest(),'verified_rounds':500,'scope_counts':dict(collections.Counter(r['scope'] for r in rows)),'compiler_sha256':a['compiler_sha256'],'software_gpu_sha256':a['gpu_sha256'],'module_verification_sha256':sha(z.read('module-verification.json')),'virt':m['modules']['virt'],'gpu':m['modules']['gpu'],'other_module_logs':{k:sha(z.read(k)) for k in sorted(z.names) if k.startswith(('virt/','gpu/')) and k.endswith('.log')}}
def radio(p,rev,tree):
 z=Artifact(p);d=z.json('bluetooth.json');m=z.json('module-verification.json')
 assert m['commit']==rev and m['tree']==tree and m['hosted_lsan_required'] and m['modules']['bluetooth']['receipt_sha256']==sha(z.read('bluetooth.json'))
 assert d['commit']==rev and d['tree']==tree and d['status']=='PASS' and d['hardware']=='NOT RUN' and d['target']=='NOT BUILT'
 assert d['asan_options']=='detect_leaks=1:halt_on_error=1' and d['new_scenarios']==217 and d['checks']==7722 and d['old_mismatches']==890 and d['candidate_mismatches']==0
 assert len(d['tests'])==16 and sum(x['status']=='PASS' for x in d['tests'].values())==11
 for k,v in d['tests'].items():
  for s in ('stdout','stderr'):assert sha(z.read(f'{k}.{s}.log'))==v[s+'_sha256']
  assert v['exit']==int(v['status']=='EXPECTED REJECTION')
 assert d['build_log_sha256']==sha(z.read('build.log'))
 return {'artifact_sha256':z.digest(),'module_verification_sha256':sha(z.read('module-verification.json')),'bluetooth':m['modules']['bluetooth'],'controls':{k:v.get('counterexamples') for k,v in d['tests'].items() if v.get('counterexamples')}}
def hidpi(p,rev,tree):
 z=Artifact(p);d=z.json('receipt.json');m=z.json('module-verification.json')
 assert m['commit']==rev and m['tree']==tree and m['hosted_lsan_required'] and m['modules']['hidpi']['receipt_sha256']==sha(z.read('receipt.json'))
 assert d['tested_commit']==rev and d['tested_tree']==tree and d['linear_pixel_checks']==15667200 and d['asan_options']=='detect_leaks=1:halt_on_error=1'
 assert d['physical_gpu']=='NOT RUN' and d['physical_dp']=='NOT RUN' and d['apple_target_link']=='BLOCKED'
 assert len(d['tests'])==11
 for k,v in d['tests'].items():assert v['exit']==0 and v['sha256']==sha(z.read(k+'.log'))
 return {'artifact_sha256':z.digest(),'module_verification_sha256':sha(z.read('module-verification.json')),'hidpi':m['modules']['hidpi'],'logs_verified':len(d['tests'])}
def legacy(p,rev,tree,repo,out):
 z=Artifact(p);base='' if 'verification.json' in z.names else next(x[:-len('verification.json')] for x in z.names if x.endswith('/verification.json'))
 d=z.json(base+'verification.json');assert d['downstream']=={'commit':rev,'tree':tree}
 out.mkdir();(out/'verification.json').write_bytes(z.read(base+'verification.json'))
 for k,v in d['lanes'].items():
  if v['status'].startswith('BLOCKED'):continue
  assert re.fullmatch(r'[a-zA-Z0-9-]+',k)
  b=z.read(base+k+'.log');assert sha(b)==v['log_sha256'];(out/(k+'.log')).write_bytes(b)
 counts=dict(collections.Counter(v['status'] for v in d['lanes'].values()));assert sorted(counts.values())==[1,3,21]
 sp.run(['python3','-B',repo/'y700_turnipmetal/v110/ci/host.py','receipt','--report',out/'verification.json','--expect-commit',rev,'--expect-tree',tree],check=True)
 return {'artifact_sha256':z.digest(),'lanes':counts,'receipt_sha256':sha(z.read(base+'verification.json'))}
if __name__=='__main__':
 a=argparse.ArgumentParser()
 for k in ('core','radio','hidpi','legacy','repo','out'):a.add_argument('--'+k,type=pathlib.Path,required=True)
 a.add_argument('commit');a.add_argument('tree');v=a.parse_args();v.out.mkdir(parents=True)
 r={'commit':v.commit,'tree':v.tree,'full':core(v.core,v.commit,v.tree),'radio':radio(v.radio,v.commit,v.tree),'hidpi':hidpi(v.hidpi,v.commit,v.tree),'legacy':legacy(v.legacy,v.commit,v.tree,v.repo,v.out/'legacy-receipt'),'hosted_lsan':True,'target':'BLOCKED','hardware':'NOT RUN'}
 (v.out/'hosted-combined-receipt.json').write_text(json.dumps(r,indent=2,sort_keys=True)+'\n')
 print('Verified all 500 case logs, old Linux gate and four source receipts on exact hosted tree.')
