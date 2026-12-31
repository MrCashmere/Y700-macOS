# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""One falsifiable ordinary host scenario per row, no target or hardware. No retries to hide failures."""
import shutil, concurrent.futures, hashlib, json, os, platform, re, shlex, subprocess as sp, sys
from pathlib import Path
import stage
ROOT=stage.ROOT; H=stage.HERE
def names(s):return s.split()
MATRIX={
 'residency':(names('empty pending-one committed-one pending-remove mixed-replace pending-clear full-128 reverted-plus-new'),names('two-commits duplicate-add duplicate-remove remove-then-restore add-then-cancel clear-then-restore rotate-owners clear-readd-clear')),
 'gop':(names('AVC24-landscape-VBR AVC30-portrait-CBR HEVC50-QHD-CQ HEVC60-UHD-Main10-CBR HEVC90-FC-portrait-VBR AVC120-HD-CQ'),names('default frames-only duration-only frames-then-short-duration duration-then-long-frames long-duration-short-frames one-millisecond clear-frame-limit clear-duration-limit firmware-cap')),
 'desktop':(names('FHD QHD UHD HD VGA'),names('native-no-scaler reject-scaled-without-engine prefer-same-raster-alt-refresh never-double-secondary stale-or-zero-generation unknown-ID-or-alias negotiated-source-ceiling unplug-replug-generation invalid-count-or-geometry'))}
# Existing upstream cases retained under distinct functions; never count compilation as a pass.
NATIVE={
'residency.cpp':names('changesWaitForACommit aCommitVisitsOnlyWhatChanged aMemberLivesUntilItsRemovalIsCommitted anyOrderOfCalls'),
'hazards.cpp':names('readsAfterWrites eachReaderHasItsOwnTime aWriteSettlesWhatWasBeforeIt dispatchesOnOneBuffer oneBarrierForMany withinAScope argumentsOfTheCommandProcessor untrackedMemory whatWasAccessed manyResourcesAndTwoThreads whatAPassGathered tablesOfBothKinds'),
'retirement.cpp':names('aWaiterFinishesUpToWhatItWaitsFor aHandlerWaitsForLaterWork aWaiterIsNotHeldUpByALaterHandler workTheGpuNeverSaw nobodyWaits theGpuIsLost stoppingAnIdleQueue whatUsesSomething everythingOnceAndInOrder'),
'pipeline_variants.cpp':names('eachSetIsMadeOnce aRefusalStays aLackOfMemoryPasses twoMakeOneAtOnce'),
'osk_policy.cpp':names('testDeviceClassification testLetters testDesktop testLocked testRise testLook testFinger testSystemKeyboard'),
'touch_keys.cpp':names('testLayout testHalves testDescriptor testKeys testTappedModifiers testHeldModifiers testRelease testShortcut'),
'gop_host.cpp':names('testPresentationContent testRefreshContract testModes testVsyncPacing testPeriodTracker testTimedPresent testFrameInfo testExternal testExternalDesktops testUndrawnFrame testPictureFormats testScaledPictures testLayers testJobs testCursorOvertakes')}
def dump(p,data):p.write_text(json.dumps(data,indent=2,sort_keys=True,allow_nan=False)+'\n')
def cmd(args,env,log):
    with log.open('ab') as f:
        f.write(('$ '+shlex.join(map(str,args))+'\n').encode());f.flush()
        sp.run(args,check=True,env=env,stdout=f,stderr=sp.STDOUT,timeout=720)
def main(a):
    s,g,m,out=(getattr(a,k).resolve() for k in ('system','graphics','mesa','out'))
    if out.exists() or a.out.is_symlink() or any(out.is_relative_to(p) for p in (s,g,m,ROOT)):raise ValueError('new output outside inputs required')
    rev=stage.git(ROOT,'rev-parse','HEAD').decode().strip()
    stage.lock(ROOT,rev);out.mkdir(parents=True)
    built=out/'stage';record=stage.stage(s,g,m,built);env=stage.ENV.copy()
    if env.get('GITHUB_ACTIONS')=='true' and ('detect_leaks=0' in env.get('ASAN_OPTIONS','') or 'detect_leaks=0' in env.get('LSAN_OPTIONS','')):raise ValueError('hosted sanitizer cannot be weakened')
    cxx=env.get('CXX','g++');flags=['-std=c++20','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all','-no-pie','-pthread']
    buildlog=out/'build.log';v=built/'fc-video/y700-macos/drivers/soc/video';gs=built/'graphics'
    cmd([sys.executable,'-B',v/'video-pin.py',v.parents[2]/'boards/erhai/board.toml',v.parents[2]/'pins/vendor-firmware.lock.toml',out/'ErhaiVideoBoard.h'],env,buildlog)
    def compile_probe(root,exe):
        cmd([cxx,*flags,'-I',out,'-I',H,'-I',gs/'driver','-isystem',root,'-isystem',root.parents[1]/'common/include',H/'rounds.cpp','-o',exe],env,buildlog)
    exe=out/'fc-probe';compile_probe(v,exe)
    # Exact previous FC generated video candidate (not the unadapted raw OnePlus header).
    sys.path.insert(0,str(H.parent/'v100'));import video_candidate
    old=video_candidate.stage(ROOT,out/'baseline');prev=out/'fc-before';compile_probe(old,prev)
    # Rebuild the first public FC desktop adapter with exactly today's exercise; missing native/active IDs and duplicate timing IDs.
    dpbase=out/'initial-desktop';dpheaders=dpbase/'v120';dpheaders.mkdir(parents=True)
    (dpheaders/'FcDesktop.h').write_bytes(stage.git(ROOT,'cat-file','blob','52d7ac9d8b32f5cc92b75b580cbc2164b1283a6d'))
    shutil.copyfile(H.parent/'DpExtTm03.h',dpbase/'DpExtTm03.h');shutil.copyfile(H/'rounds.cpp',dpheaders/'rounds.cpp')
    olddp=out/'desktop-before'
    cmd([cxx,*flags,'-I',out,'-I',gs/'driver','-isystem',v,'-isystem',v.parents[1]/'common/include',dpheaders/'rounds.cpp','-o',olddp],env,buildlog)
    dpfails=[]
    for profile in range(5):
        q=sp.run([olddp,'desktop',str(profile),'5'],env=env,text=True,capture_output=True,timeout=60)
        if q.returncode!=1 or q.stdout!='4 checks 3 differences\n' or q.stderr.count('diff line ')!=3 or 'Sanitizer' in q.stderr:raise ValueError('initial desktop control mismatch: '+str(q))
        dpfails.append({'profile':profile,'exit':q.returncode,'output':q.stdout,'differences':q.stderr.splitlines()})
    dump(out/'baseline-desktop.json',dpfails)
    todo=[]; comparisons=[]
    for group,(shapes,ops) in MATRIX.items():
        for i,x in enumerate(shapes):
            for j,y in enumerate(ops):
                todo.append((f'{group}/{x}/{y}',[exe,group,str(i),str(j)],'FC active staged VT' if group=='gop' else 'FC read-only DP contract' if group=='desktop' else 'G120 StagedSet with differential snapshot'))
                if group=='gop':comparisons.append((x+'/'+y,[prev,group,str(i),str(j)]))
    for file,tests in NATIVE.items():
        gp=file=='gop_host.cpp';osk=file in ('touch_keys.cpp','osk_policy.cpp')
        src=(s/'drivers/soc/display/NativeGopDisplay/tests' if gp else built/'system-reference/userland/osk/tests' if osk else gs/'tests')/file
        # Replace only the test dispatcher with a single chosen named function; unchanged assertion bodies.
        orig=src.read_text();pre=orig[:orig.rindex('int main(')]
        for f in tests:
            if len(re.findall(r'\bvoid\s+'+f+r'\s*\(\s*\)\s*\{',pre))!=1:raise ValueError('not a single ordinary case: '+f)
        has_counter=file in ('hazards.cpp','retirement.cpp','pipeline_variants.cpp','gop_host.cpp')
        run='\n#include <cstring>\nint main(int argc,char **argv){if(argc!=2)return 2;\n'
        for name in tests:run+=f'if(!std::strcmp(argv[1],"{name}")) {{ {name}(); return '+('failures!=0' if has_counter else '0')+'; }\n'
        f=out/(file+'.driver.cpp');f.write_text(pre+run+'return 2;}\n')
        includes=['-iquote',src.parent]
        if gp:includes+=['-I',s/'drivers/soc/display/NativeGopDisplay','-I',s/'drivers/common/include','-I',gs]
        x=out/(file+'.run')
        # All unselected tests remain compiled, hence intentionally unused static functions in the selective dispatcher.
        cmd([cxx,*flags,*(['-std=c++17'] if osk else []),'-Wno-unused-function',*includes,f,'-o',x],env,buildlog)
        for name in tests:todo.append((file+'/'+name,[x,name],'S120 keyboard policy reference (not FC GUI)' if osk else 'S120 display reference (not FC scanout)' if gp else 'G120 portable driver API'))
    assert len(todo)==229 and len(set(n for n,_,_ in todo))==229
    rows=[]
    def case(item):
        i,(name,args,scope)=item
        p=sp.run(args,env=env,capture_output=True,text=True,timeout=80);log=out/f'R{i}.log';log.write_text(p.stdout+p.stderr)
        diags=bool(re.search(r'AddressSanitizer|LeakSanitizer|runtime error:',p.stdout+p.stderr))
        result={'round':i,'name':name,'scope':scope,'exit':p.returncode,'sanitizer':diags,'log_sha256':stage.digest(log),'status':'PASS' if p.returncode==0 and not diags else 'FAIL'}
        print(f'R{i} {result["status"]} {name}',flush=True);return result
    with concurrent.futures.ThreadPoolExecutor(max_workers=3) as pool:rows=list(pool.map(case,enumerate(todo,511)))
    negatives=[]
    for name,args in comparisons:
        p=sp.run(args,env=env,capture_output=True,text=True,timeout=60)
        match=re.fullmatch(r'(\d+) checks (\d+) differences\n',p.stdout)
        if not match or 'Sanitizer' in p.stderr or (p.returncode!=int(bool(int(match[2])))):raise ValueError('baseline fixture failed '+name+': '+p.stderr[:240])
        negatives.append({'profile_case':name,'checks':int(match[1]),'differences':int(match[2]),'details':p.stderr.strip()})
    dump(out/'baseline-gop.json',negatives)
    result={'rounds':rows,'count':len(rows),'stage_commit':record['commit'],'tree':record['tree'],'system':stage.S,'graphics':stage.G,'mesa':stage.M,
            'host':platform.machine(),'asan_options':env.get('ASAN_OPTIONS','(toolchain default)'),'target':'NOT BUILT','hardware':'NOT RUN',
            'original_gop_cases_with_difference':sum(n['differences']>0 for n in negatives),'build_log_sha256':stage.digest(buildlog)}
    dump(out/'native.json',result);stage.lock(ROOT,rev)
    if any(r['status']!='PASS' for r in rows) or result['original_gop_cases_with_difference']!=18:raise ValueError('host result or historical control mismatch; inspect native.json')
    print('PASS 229 source-bound cases; 18 of 60 baseline GOP scenarios independently failed; no device')
