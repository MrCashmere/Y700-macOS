#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Stage the FC 1.0.1 audio sources and backport only 8a93513's digital PCM gain."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess as sp
import sys
import tempfile

HERE=Path(__file__).resolve().parent
BASE=HERE.parent.parent/'v100'
ROOT=HERE.parents[2]
UPSTREAM='7e6ee045c7da64aacc8f24fb7ec8e6a7ea2e34e0'
CHANGE='8a93513af622676bb0d4acb321c6c01a80dab7a6'
AUDIO='drivers/soc/audio'
OLD='    else if(level!=100) for(unsigned i=0;i<n*channels;++i) dst[i]=int(dst[i])*int(level)/100;'
NEW="""    else if(level!=100) {
        // Match the raw -36..0 dB input level dictionary rather than raw percent.
        // Upstream 8a93513 (percyHu1997); FC signed rounding from OutputVolume.h.
        const int32_t gain=sm8750_audio_input_q15(level);
        for(unsigned i=0;i<n*channels;++i) dst[i]=erhai_output_scale_sample(dst[i],gain);
    }"""
PRE={
    'CapturePipeline.cpp':'594860b055e66334561770a3f5c235900bc8c6087867d3b459a7dcbde9ec6209',
    'OutputVolume.h':'cea8e987554aee009c05dcab2ab8eecb2206bcaacf2bf737be6ee26101737234',
    'Sm8750Audio/AudioCapture.h':'e08f0f973570fda9981af9729f4f635a52c315be7e1745ab4bab8e001dcc076e',
    'Sm8750Audio/AudioLevelDictionary.h':'2f765ba409ea0fae846230b7db22b08b3ffc0b0bb76adebe4ea98d394738ef71',
}
def sha(data):return hashlib.sha256(data).hexdigest()
def one(src,a,b):
    if src.count(a)!=1:raise ValueError('FC audio source drift: '+a[:60])
    return src.replace(a,b)
def adapt(audio):
    """Apply to exactly the legacy generated FC audio tree, not another board."""
    for name,want in PRE.items():
        path=audio/name
        if path.is_symlink() or sha(path.read_bytes())!=want:
            raise ValueError('unrecognized generated FC audio dependency: '+name)
    p=audio/'CapturePipeline.cpp'
    old=p.read_text()
    candidate=one(old,'#include "CapturePipeline.h"', '#include "CapturePipeline.h"\n#include "OutputVolume.h"\n#include "Sm8750Audio/AudioCapture.h"')
    candidate=one(candidate,OLD,NEW)
    return old,candidate
def splice(src):
    # Dimensions, buffers and all three actual methods; no mock implementation
    # of production gain or pop/control/request. Only the test fills PCM samples.
    fields=re.findall(r'\bfifoFrames=(\d+)\b',src)
    if fields!=['16384']:raise ValueError('unexpected FC audio FIFO dimensions')
    parts=['constexpr unsigned fifoFrames='+fields[0]+';']
    for marker in ('constexpr unsigned channels=', 'int16_t fifo[fifoFrames][channels];','unsigned wr, rd, frames, level=','bool mute;','uint32_t epoch, openedEpoch, tokenBase;','bool want, attempted,'):
        row=next(x for x in src.splitlines() if x.startswith(marker))
        parts.append(row)
    # Extract only the fields consumed by those exact methods; other variables
    # keep the source declarations but are not used by the host fixture.
    for marker in ('void requestLocked(bool input)', 'unsigned popLocked(int16_t *dst,unsigned count)', 'void controlLocked(int gain,int muted)'):
        i=src.index(marker+' {')
        parts.append(src[i:src.index('\n}',i)+2])
    return '\n'.join(parts)+'\n'
def execute(audio,src,name,work):
    (work/'capture.inc').write_text(splice(src))
    exe=work/name
    cmd=[os.environ.get('CXX','c++'),'-std=c++17','-O2','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all','-I',str(audio),'-I',str(work),str(HERE/'gain_host.cpp'),'-o',str(exe)]
    if sys.platform.startswith('linux'):cmd[1:1]=['-no-pie','-fno-pie']
    sp.run(cmd,check=True)
    env=dict(os.environ)
    # LSan unavailable under the replay sandbox's ptrace restriction. Keep
    # ASan and UBSan enabled; no leak conclusion.
    env['ASAN_OPTIONS']='detect_leaks=0:halt_on_error=1'
    env['UBSAN_OPTIONS']='halt_on_error=1'
    p=sp.run([exe],env=env,capture_output=True,text=True)
    if p.stderr:raise RuntimeError(p.stderr)
    if p.returncode not in (0,2):raise RuntimeError('unexpected host failure '+str(p.returncode))
    row=json.loads(p.stdout)
    if row['checks']<65536*101:raise RuntimeError('replay incomplete')
    if (p.returncode==2)!=(row['sample_mismatches']>0):raise RuntimeError('inconsistent replay')
    return row
def drift_checks(audio, work):
    # Each relevant dependency must be recognized before any rewrite. Use
    # only a copy of the four public inputs; neither the generated output nor
    # the original repository is damaged.
    probe=work/'drift-input'
    for name in PRE:
        dest=probe/name
        dest.parent.mkdir(parents=True,exist_ok=True)
        shutil.copyfile(audio/name,dest)
    adapt(probe)
    failures=0
    for name in PRE:
        target=probe/name
        original=target.read_bytes()
        target.write_bytes(original+b'\n// stale fixture')
        try:
            adapt(probe)
        except ValueError:
            failures+=1
        else:
            raise RuntimeError('wrong audio dependency accepted: '+name)
        target.write_bytes(original)
    return {'rejected':failures,'cases':len(PRE)}

def existing_audio_regressions(audio,work):
    # Re-run the pre-existing playback volume and source-buffer tests, not
    # privilege, device, or hardware-facing tests.
    cases={'playback-volume':'output_volume.cpp','source-buffer':'data_source.cpp'}
    env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0:halt_on_error=1',UBSAN_OPTIONS='halt_on_error=1')
    result={}
    for name,file in cases.items():
        binary=work/name
        cmd=[os.environ.get('CXX','c++'),'-std=c++17','-O2','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all','-I',str(audio),str(audio/'tests'/file),'-o',str(binary)]
        if sys.platform.startswith('linux'):cmd[1:1]=['-no-pie','-fno-pie']
        sp.run(cmd,check=True)
        run=sp.run([binary],env=env,capture_output=True,text=True)
        if run.returncode or run.stderr:raise RuntimeError(name+': '+run.stderr)
        result[name]=dict(status='PASS',stdout=run.stdout.strip())
    return result

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--system',type=Path,required=True,help='clean public 1.1.0 system reference at fixed commit')
    p.add_argument('--out',type=Path,required=True,help='new output directory outside source checkouts')
    a=p.parse_args()
    system=a.system.resolve(); out=a.out.resolve()
    if (a.out.is_symlink() or out.exists() or out.is_relative_to(ROOT) or out.is_relative_to(system)):
        p.error('new output outside source checkouts required')
    def git(*x):return sp.check_output(['git','-C',system,*x],text=True).strip()
    if git('rev-parse','HEAD')!=UPSTREAM or git('status','--porcelain'):
        p.error('fixed clean upstream reference required')
    upstream=(system/AUDIO/'CapturePipeline.cpp').read_text()
    if ('const int32_t gain=sm8750_audio_input_q15(level);' not in upstream or
        'dst[i]=erhai_output_scale_sample(dst[i],gain);' not in upstream):
        p.error('upstream gain contract changed')
    # Reuse the exact existing FC audio source generator, including its prior
    # speaker fix; the same headers are consumed by the production patch.
    sys.path.insert(0,str(BASE))
    import audio_candidate
    out.mkdir()
    audio=audio_candidate.stage(ROOT,out/'audio')
    old,new=adapt(audio)
    with tempfile.TemporaryDirectory(prefix='tm110-gain-') as temp:
        before=execute(audio,old,'before',Path(temp))
        after=execute(audio,new,'after',Path(temp))
        drift=drift_checks(audio,Path(temp))
        legacy=existing_audio_regressions(audio,Path(temp))
    if before['checks']!=after['checks'] or before['sample_mismatches']==0 or after['sample_mismatches']!=0:
        raise RuntimeError('FC differential PCM gain regression failed')
    target=audio/'CapturePipeline.cpp'
    target.write_text(new)
    result={'status':'PASS_FC_HOST_REPLAY','system_reference':UPSTREAM,'reference_change':CHANGE,'board':'TB322FC',
        'before':before,'after':after,'drift_checks':drift,'existing_regressions':legacy,'input_digests':PRE,'output_capture_sha256':sha(target.read_bytes()),
        'sanitizers':['address','undefined'],'leak_check':False,'hardware_tested':False,
        'runtime_tested':False,'recording':False,'scope':'generated FC PCM processing methods only'}
    (out/'verification.json').write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps(result,indent=2))
if __name__=='__main__':main()
