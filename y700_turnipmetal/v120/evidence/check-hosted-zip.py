# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Verify the portable public GitHub Actions 500-case ZIP after download. No devices; no ZIP extraction."""
import argparse,collections,hashlib,json,pathlib,zipfile
def digest(b):return hashlib.sha256(b).hexdigest()
def verify(path,revision,tree):
    z=zipfile.ZipFile(path); names=z.namelist()
    if len(names)!=len(set(names)):raise ValueError('duplicate archive entry')
    def read(k):
        info=z.getinfo(k)
        if info.file_size>40_000_000 or info.is_dir():raise ValueError('not a bounded regular result: '+k)
        return z.read(info)
    header=json.loads(read('verification.json'));n=json.loads(read('native/native.json'));a=json.loads(read('air/air.json'))
    if header['stage_commit']!=revision or header['tree']!=tree:raise ValueError('not the requested exact source')
    for k in ('stage_commit','tree','system','graphics','mesa'):
        if n[k]!=header[k] or a[k]!=header[k]:raise ValueError('mixed worktrees: '+k)
    if header['system']!='f54fbf6c57a8a744725562eb211d82712d6c9869' or header['graphics']!='13d1782c909ceb9c2be45ab45d6e3fd8f5826193' or header['mesa']!='410402205e4a54f6b596f30afbfa48903b2a574b' or a['llvm']!='21.1.8':raise ValueError('changed official pin')
    if n['asan_options']!='detect_leaks=1:halt_on_error=1':raise ValueError('not the hosted leak gate')
    for key,group in (('native_sha256','native'),('air_sha256','air')):
        if header[key]!=digest(read(f'{group}/{group}.json')):raise ValueError('aggregate receipt digest differs: '+group)
        child=n if group=='native' else a
        if child['build_log_sha256']!=digest(read(f'{group}/build.log')):raise ValueError('build log digest differs: '+group)
    rows=header['rows']
    if header['count']!=500 or n['count']!=229 or a['count']!=271 or rows!=n['rounds']+a['rounds']:raise ValueError('incomplete')
    if len({r['name'] for r in rows})!=500 or [r['round'] for r in rows]!=list(range(511,1011)):raise ValueError('duplicate or missing cases')
    for r in rows:
        group='native' if r['round']<=739 else 'air'
        if r['status']!='PASS' or (group=='native' and (r['sanitizer'] or r['exit']!=0)):raise ValueError('failed case: '+r['name'])
        if r['log_sha256']!=digest(read(f'{group}/R{r["round"]}.log')):raise ValueError('case log changed: '+r['name'])
    bg=json.loads(read('native/baseline-gop.json'));bd=json.loads(read('native/baseline-desktop.json'))
    if len(bg)!=60 or len({x['profile_case'] for x in bg})!=60 or sum(x['differences']>0 for x in bg)!=18:raise ValueError('missing historical GOP controls')
    if sorted(x['profile'] for x in bd)!=list(range(5)) or any(x['exit']!=1 or len(x['differences'])!=3 for x in bd):raise ValueError('missing initial adapter controls')
    refs={'commit':revision,'tree':tree,'public_workflow_artifact_sha256':digest(path.read_bytes()),'compiler_so':a['compiler_sha256'],'gpu_so':a['gpu_sha256'],'verified_case_logs':len(rows),'scope_counts':dict(collections.Counter(r['scope'] for r in rows)),'asan_options':n['asan_options'],'apple_target':'NOT RUN','hardware':'NOT RUN','requested_arm_device':'NOT CONNECTED'}
    return refs
if __name__=='__main__':
    ap=argparse.ArgumentParser();ap.add_argument('archive',type=pathlib.Path);ap.add_argument('commit');ap.add_argument('tree');args=ap.parse_args()
    print(json.dumps(verify(args.archive,args.commit,args.tree),indent=2))
