# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Y700 FC main 1.2.0 source-only validation. No target, install or release path."""
import argparse,copy,json,sys,subprocess as sp
from pathlib import Path
import stage
def main():
    extras={'bluetooth':'radio/run.py','virt':'virt/run.py','gpu':'gpu_target/run.py','hidpi':'hidpi/check.py','frame-profile':'framestudy/compare.py'}
    if sys.argv[1:2] and sys.argv[1] in extras:
        raise SystemExit(sp.call([sys.executable,'-B',str(stage.HERE/extras[sys.argv[1]]),*sys.argv[2:]]))
    ap=argparse.ArgumentParser(description=__doc__,epilog='Independent gates: bluetooth --out NEW; virt {stage,host,stack}; gpu --system S120 --graphics G120 --out NEW; hidpi --inputs LEGACY --out NEW. Each subcommand accepts --help.');ap.add_argument('action',choices=('stage','native','air','bugs'))
    for k in ('system','graphics','mesa','out'):ap.add_argument('--'+k,type=Path,required=True)
    ap.add_argument('--llvm',type=Path,help='LLVM 21.1.8 prefix; required for air or bugs')
    a=ap.parse_args();o=a.out.resolve()
    if a.out.is_symlink() or o.exists() or any(o.is_relative_to(p.resolve()) for p in (a.system,a.graphics,a.mesa,stage.ROOT)):ap.error('new direct output outside inputs required')
    if a.action in ('air','bugs') and not a.llvm:ap.error('--llvm is required for 271 AIR cases')
    if a.action=='stage':r=stage.stage(a.system.resolve(),a.graphics.resolve(),a.mesa.resolve(),o);print(f"FC source: {len(r['patches'])} Mesa patches; target NOT BUILT")
    elif a.action=='native':
        import audit
        audit.main(a)
    elif a.action=='air':
        import air_run
        air_run.main(a)
    else:
        import audit,air_run
        o.mkdir(parents=True);b=copy.copy(a);b.out=o/'native';audit.main(b)
        b.out=o/'air';air_run.main(b,o/'native/stage')
        n=json.loads((o/'native/native.json').read_bytes());v=json.loads((o/'air/air.json').read_bytes())
        if any(n[k]!=v[k] for k in ('tree','stage_commit','system','graphics','mesa')):raise ValueError('receipts from different sources')
        rows=n['rounds']+v['rounds']
        if [r['round'] for r in rows]!=list(range(511,1011)) or len({r['name'] for r in rows})!=500 or any(r['status']!='PASS' for r in rows):raise ValueError('500 distinct successful source cases required')
        for r in rows:
            p=o/('native' if r['round']<740 else 'air')/f'R{r["round"]}.log'
            if stage.digest(p)!=r['log_sha256']:raise ValueError('altered per-case log')
        audit.dump(o/'verification.json',{**{k:n[k] for k in ('tree','stage_commit','system','graphics','mesa')},'count':500,'rows':rows,'native_sha256':stage.digest(o/'native/native.json'),'air_sha256':stage.digest(o/'air/air.json'),'target':'NOT BUILT','hardware':'NOT RUN'})
        print('500/500 distinct host scenarios, R511–R1010. Native Apple hardware NOT run.')
if __name__=='__main__':main()
