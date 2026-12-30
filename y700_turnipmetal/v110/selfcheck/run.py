#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Five independent oracles + five semantic counterexamples against exact generated FC headers."""
import argparse, hashlib, json, os, subprocess as sp, sys, tempfile
from pathlib import Path
HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[2]
sys.path.insert(0,str(HERE.parent/'ci'))
import host
SRC=HERE/'probe.cpp'
# Each case uses only the listed transitive local headers, pinned byte for byte.
CASES={
 3:('display/dp/drivers/soc/dp','DpLinkTrain.h',{'DpLinkTrain.h':'5c66063acd6f446e3310c602f54aa59a2c75f73fa2d13d3a4b8f03bfeab1d531','DpEdid.h':'55cce76e2eb505d7e0e4e01eab2163d4da4ce3cc0add23754f515b6fea9f0ead','DpPort.h':'6127208dd59e8fa7e4f7d9d5b26de8d656fdeffedc86b678b9fa2a33c1802f71','DpHw.h':'4cde6ac5f02fe215774f355cfde35bbcd4890156f6e092e34f9a3667fe861990','Wcd9390.h':'8fcd1be515ea9edf750ae2dd8bdb43b4823cb88a25cdf1e360939b90aaa6bcd5'},'out.validSymbolsDenominator = tuDenominator;', 'out.validSymbolsDenominator = tuDenominator + 1;',1),
 4:('display/color','Layout.h',{'Layout.h':'970b68fcb8c86a75b3e227b53f0e133c470bea86d964b283faaebc5a78e0be98','SurfacePixels.h':'5c26b46faf4d4eeaa64c8fe8e3e30971a2ac5223f2a957801bfb8cce5ca73680'},'- 2*seamSamples*h*4','- 0*seamSamples*h*4',1),
 5:('fc8-user-driver/driver','Hazards.h',{'Hazards.h':'118e2091c685ec3cf9084185bc95eff976154e8f685714c8183c57c1e13547a1'},'if (writes) forEachBit(state.readers','if (false && writes) forEachBit(state.readers',1),
 7:('power/candidate','ChargeContract.h',{'ChargeContract.h':'a46c4137c068a258cc4274f5541e92a9363326b8b95a6078d9ed02a34c8f2e9e'},'<= SM8750_CONTRACT_FRESH_MS;','< SM8750_CONTRACT_FRESH_MS;',2),
 8:('storage/source/y700-macos/drivers/soc/ufs','UfsAsyncQueue.h',{'UfsAsyncQueue.h':'07dd6066822d20a9ae20ea169b6b08780eea4893b95d248faa1111c69809ae20'},'if (busy > peak) peak = busy;', 'if (busy > peak) peak = busy - 1;',1),
}
def sha(b):return hashlib.sha256(b).hexdigest()
def exercise(stage,num,work):
    loc,primary,pins,before,after,count=CASES[num]
    row={'headers':pins,'source_dir':loc,'semantic_control':[before,after]}
    cc=os.environ.get('Y700_HOST_CXX',os.environ.get('CXX','c++'))
    opts=[cc,'-std=c++20','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',f'-DROUND={num}']
    if sys.platform.startswith('linux'):opts+=['-fno-pie','-no-pie']
    for label in ('candidate','control'):
        d=work/f'{num}-{label}';d.mkdir()
        for name,digest in pins.items():
            contents=(stage/loc/name).read_bytes()
            if sha(contents)!=digest:raise ValueError('unexpected generated header: '+name)
            if label=='control' and name==primary:
                s=contents.decode()
                if s.count(before)!=count:raise ValueError('semantic control anchor count changed')
                contents=s.replace(before,after).encode()
            (d/name).write_bytes(contents)
        sp.run([*opts,'-I',d,SRC,'-o',d/'probe'],check=True)
        proc=sp.run([d/'probe'],capture_output=True,text=True,timeout=45,
                    env=os.environ|{'ASAN_OPTIONS':'detect_leaks=0:halt_on_error=1','UBSAN_OPTIONS':'halt_on_error=1'})
        obs=json.loads(proc.stdout);expected=0 if label=='candidate' else 2
        if (proc.returncode!=expected or obs['round']!=num or obs['checks']<=0 or
            (obs['mismatches']>0)!=(label=='control') or
            any(not ln.startswith('behavior mismatch line ') for ln in proc.stderr.splitlines())):
            raise ValueError(f'round {num} {label}: {proc.returncode} {obs} {proc.stderr}')
        row[label]=dict(obs,exit=proc.returncode,stderr=proc.stderr.splitlines(),header_sha256=sha((d/primary).read_bytes()))
    if row['candidate']['checks']!=row['control']['checks']:raise ValueError('different populations')
    row['compile']=[*opts,'-I','<isolated-inputs>','selfcheck/probe.cpp','-o','<exe>']
    return row
def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--stage',required=True,type=Path);p.add_argument('--out',required=True,type=Path)
    a=p.parse_args();stage=a.stage.resolve();out=a.out.resolve()
    if a.out.is_symlink() or out.exists() or out.is_relative_to(ROOT) or out.is_relative_to(stage):p.error('new external output required')
    if host.git(ROOT,'status','--porcelain','--untracked-files=all'):p.error('clean checkout required')
    ref={'commit':host.git(ROOT,'rev-parse','HEAD'),'tree':host.git(ROOT,'rev-parse','HEAD^{tree}')}
    base=host.receipt(stage/'verification.json',ref)
    res={'schema':1,'downstream':ref,'source_inputs':base['source_inputs'],'toolchain':base['toolchain'],'full_v3_sha256':sha((stage/'verification.json').read_bytes()),'probe_sha256':sha(SRC.read_bytes()),'device_or_target':'NOT RUN','rounds':{}}
    # Read only logs that the independent full receipt verifier just matched to this Git tree.
    def lane(name):return json.loads((stage/(name+'.log')).read_text())
    def metric(num,source,population,checks,bad,negative,label):
        if checks<=0 or bad!=0 or negative<=0:raise ValueError('failed or missing behavior evidence for '+str(num))
        res['rounds'][num]={'lane':source,'log_sha256':base['lanes'][source]['log_sha256'],'population':population,
                            'candidate':{'checks':checks,'mismatches':bad},'comparison':{'kind':label,'mismatches':negative}}
    w=lane('fc-wifi-scan-lifecycle');au=lane('fc-capture-gain');o=lane('fc-volume-orientation');g=lane('compiler-cohort')
    for n,k in ((1,'terminal'),(2,'wrap')):
        metric(n,'fc-wifi-scan-lifecycle',k,w['after'][k+'_checks'],w['after'][k+'_mismatches'],
               w['historical_c475cf2'][k+'_mismatches'],'actual c475cf2 generated FC preimage')
    metric(6,'fc-capture-gain','changing gain during a partial FIFO read',au['after']['transition_checks'],au['after']['transition_mismatches'],
           au['before']['transition_mismatches'],'historical FC pre-gain path, not a new c475cf2 regression')
    metric(9,'fc-volume-orientation','long acknowledgment-loss sequences',o['long_events'],o['long_candidate_mismatches'],
           o['long_legacy_mismatches'],'historical fixed-orientation mapping, not a new c475cf2 regression')
    metric(10,'compiler-cohort','binary32 half-integers and adjacent values',g['midpoint_cases'],g['midpoint_candidate_mismatches'],
           g['midpoint_old_mismatches'],'previous graphics101 scalar lowering, not a new c475cf2 regression')
    cc=os.environ.get('Y700_HOST_CXX',os.environ.get('CXX','c++'))
    res['probe_toolchain']={'version':sp.check_output([cc,'--version'],text=True).splitlines()[0],
                            'target':sp.check_output([cc,'-dumpmachine'],text=True).strip()}
    with tempfile.TemporaryDirectory(prefix='fc-selfcheck-') as name:
        for num in CASES:
            res['rounds'][num]=row=exercise(stage,num,Path(name))
            print(num,row['candidate']['checks'],'checks;',row['control']['mismatches'],'intentional counterexamples',flush=True)
    if set(res['rounds'])!=set(range(1,11)):raise ValueError('incomplete ten-round report')
    out.mkdir();(out/'verification.json').write_text(json.dumps(res,indent=2,sort_keys=True)+'\n')
if __name__=='__main__':main()
