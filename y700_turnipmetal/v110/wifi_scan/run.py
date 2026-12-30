#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""FC connected-scan lifecycle overlay on the verified 64-bit source stage."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess as sp
import sys
import tempfile

HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[2]
SYSTEM='7e6ee045c7da64aacc8f24fb7ec8e6a7ea2e34e0'
REF='d86c31cb9387281d2f22fe01c85b44be523b9803'
DRIVER=Path('wifi/y700-macos/drivers/soc/wifi/Sm8750Wifi')
INPUTS={
    'Sm8750Wifi.cpp':'be0d96f04683bd658812dfcda9981d2cdfe7d6d5aaeda503807eb585c1c713c8',
    'WifiNameScan.h':'64bd3f15bbde1b0135313c33ff10187f3ac2b2ee85e00203e5b57a05a0545f88',
    'WifiWmi.h':'53099fd2ca384c7afb10c71512a3780261da4744d51273e0d3236ed6aa99f986',
    'WifiDp.h':'2b9cce1a28f7bff5ab92f04f9b59ed446fa0d2f76eb79441d81fb01b7b46e2c8',
    'WifiHtVht.h':'631a58eb668b8af759c5e0cec32cb38730fd3a5775a3488e99a2615db2eaaaef',
}
def sha(p):return hashlib.sha256(p.read_bytes()).hexdigest()
def one(src,a,b):
    if src.count(a)!=1:raise ValueError('unexpected scan source near '+a[:80])
    return src.replace(a,b)
def fn(src,name):
    a=src.index(name);b=src.index('\n}',a)+2
    return src[a:b]
def adapt(driver, *, historical=False):
    for k,want in INPUTS.items():
        if (driver/k).is_symlink() or sha(driver/k)!=want:raise ValueError('unexpected prior FC Wi-Fi stage: '+k)
    cpp=(driver/'Sm8750Wifi.cpp').read_text();names=(driver/'WifiNameScan.h').read_text()
    event=fn(cpp,'bool bgScanEvent(')
    eventNew=one(event,'if (gBgScan != kBgScanSent || ev.scanId != gBgScanIdNow) return true;',
                     'if (gBgScan != kBgScanSent || ev.scanId != gBgScanIdNow || gBgScanDone) return true;')
    turn=fn(cpp,'__attribute__((noinline)) void bgScanTurn(')
    turnNew=one(turn,'''  // (review of ee9980a, #3) with the menu binding on (sm8750-wifi-apple80211), a scan again every sm8750-wifi-bgscan s while
  // associated, so that the menu's snapshot follows the networks around; without it only the fast pass's one
  if (gBgScan == kBgScanOver &&''','''  // d86c31c (yzddmr6): a connected periodic scan takes the radio off channel.
  // FC retains its existing idle interval and initial/explicit/weak-signal arms.
  if (idle && gBgScan == kBgScanOver &&''')
    turnNew=one(turnNew,'gBgScanNext = every ? now + uint64_t(every) * 1000 : 0;',
          '''const uint64_t interval = uint64_t(every) * 1000;
    gBgScanNext = every ? (UINT64_MAX - now < interval ? UINT64_MAX : now + interval) : 0;''')
    turnNew=one(turnNew,'now > gBgScanAt + gArgs.scanWaitMs + 3000',
          '(now >= gBgScanAt && now - gBgScanAt > uint64_t(gArgs.scanWaitMs) + 3000)')
    turnNew=one(turnNew,'    gBgScan = kBgScanOver;\n    // 2026',
          '''    gBgScan = kBgScanOver;
    // Even a queued terminal event cannot publish a result after a local stop.
    const bool complete = gBgScanDone && !gBgScanRefused && !stopping;
    // 2026''')
    turnNew=one(turnNew,'if (gBgScanDone && !gBgScanRefused) {','if (complete) {')
    turnNew=one(turnNew,'const bool publish = gBgScanDone && !gBgScanRefused &&','const bool publish = complete &&')
    turnNew=one(turnNew,'liveBgEnded(gBgScanDone && !gBgScanRefused);','liveBgEnded(complete);')
    turnNew=one(turnNew,'gBgScanRefused ? "did not complete" : gBgScanDone ? "ended" : stopping ? "was cut short by the stop" : "ran out of time"',
        'stopping ? "was cut short by the stop" : gBgScanRefused ? "did not complete" : complete ? "ended" : "ran out of time"')
    original=cpp
    cpp=one(one(cpp,event,eventNew),turn,turnNew)
    # Do not change the existing FC caller's policy for initial scans,
    # signal-triggered arms, idle loops or live ask handling.
    keep=(
        'gArgs.bgScanS && gBgScan == kBgScanOver)',
        'gBgScan = gPass.fast || gArgs.bgScanS ? kBgScanArmed : kBgScanNone;',
        'if ((request.nativeOwner && gArgs.bgScanS) || gLive.bgRide) bgScanTurn(owner, now, true, false, true);',
        'bgScanTurn(owner, now, mayScan, stopping);',
        'liveScanTurn(owner, now, mayScan);',
    )
    if any(cpp.count(marker)!=1 or original.count(marker)!=1 for marker in keep):
        raise ValueError('FC caller graph drift')
    preserved=fn(original,'__attribute__((noinline)) void liveScanTurn(')
    if preserved!=fn(cpp,'__attribute__((noinline)) void liveScanTurn('):
        raise ValueError('live ask callback drift')
    # Match the existing scanCompleted contract: cancelled/dequeued/failed
    # events cannot publish a false successful name scan.
    names=one(names,'if (!n.done && nowMs <= n.sentAt + waitMs) return kNameScanWait;',
        'if (!n.done && (nowMs < n.sentAt || nowMs - n.sentAt <= waitMs)) return kNameScanWait;')
    names=one(names,'''  } else if (ev.type & kWmiScanEvCompleted) {
    ++n.ran;
    n.done = true;''','''  } else if (ev.type & kWmiScanEvCompleted) {
    if (scanCompleted(ev)) ++n.ran;
    else ++n.refused;
    n.done = true;''')
    if historical:
        # Byte identities independently recorded by a clean c475cf2 full v3 rebuild.
        wanted=['efbf7f8cd48d1bad0aa3a7d5b25cccbc884c2ce22737e49c64d57fe11e65c305',
                '8ef778a8b6e2804fbb103aff6a11ca0bbafec92883c2f48d600d8be310313f90']
        if [hashlib.sha256(x.encode()).hexdigest() for x in (cpp,names)]!=wanted:
            raise ValueError('c475cf2 FC Wi-Fi preimage differs')
        return cpp,names
    # A dequeued request ran neither to success nor to timeout. Account it
    # once as not run in the same worker summary as the other terminal refusals.
    names=one(names, '    n.done = true;   // taken off the firmware\'s queue without running',
        '    ++n.refused;\n    n.done = true;   // dequeued without running')
    # Serial zero is a sentinel in both bgRide and liveAskEnd's return contract.
    # Skip it on rollover; existing modulo comparisons still advance across it.
    names=one(names,'  return ++a.serial;',
        '  if (!++a.serial) ++a.serial; // reserve zero for no ask across rollover\n  return a.serial;')
    return cpp,names
def splice(cpp):
    a=cpp.index('enum : uint32_t { kBgScanNone');b=cpp.index('bool bgScanEvent(',a)
    globals=cpp[a:b]
    chunks=[globals,fn(cpp,'bool bgScanEvent('),fn(cpp,'void liveBgEnded('),
            fn(cpp,'__attribute__((noinline)) void bgScanTurn('),
            fn(cpp,'void nameScanStop('),fn(cpp,'__attribute__((noinline)) void userStopScans(')]
    return '\n'.join(chunks)+'\n'
def exercise(driver,cpp,names,work,phase):
    sub=work/phase;sub.mkdir()
    (sub/'WifiNameScan.h').write_text(names)
    (sub/'callbacks.inc').write_text(splice(cpp))
    exe=sub/'scan-host'
    flags=['-std=c++20','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all']
    if sys.platform.startswith('linux'):flags+=['-no-pie','-fno-pie']
    sp.run([os.environ.get('Y700_HOST_CXX',os.environ.get('CXX','c++')),*flags,'-I',sub,
            '-I',driver,'-I',work,HERE/'scan_host.cpp','-o',exe],check=True)
    r=sp.run([exe],env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0:halt_on_error=1',UBSAN_OPTIONS='halt_on_error=1'),
             text=True,capture_output=True,timeout=45)
    if r.stderr or r.returncode not in (0,2):raise RuntimeError('host replay: '+r.stderr)
    data=json.loads(r.stdout)
    if (r.returncode==2)!=(data['mismatches']>0):raise RuntimeError('inconsistent scan replay')
    return data
def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--wifi',type=Path,required=True,help='verified v110/wifi output containing wifi/ and verification.json')
    p.add_argument('--system',type=Path,required=True,help='fixed clean OnePlus 1.1.0')
    p.add_argument('--out',type=Path,required=True)
    a=p.parse_args()
    prior=a.wifi.resolve();system=a.system.resolve();out=a.out.resolve()
    if out.exists() or a.out.is_symlink() or any(out.is_relative_to(x) for x in (ROOT,prior,system)):
        p.error('new output outside all inputs required')
    def git(*args):return sp.check_output(['git','-C',system,*args],text=True).strip()
    if git('rev-parse','HEAD')!=SYSTEM or git('status','--porcelain'):
        p.error('fixed clean system 1.1.0 required')
    upstream=(system/'drivers/soc/wifi/Sm8750Wifi/Sm8750Wifi.cpp').read_text()
    if 'if (idle && gBgScan == kBgScanOver' not in upstream:
        p.error('upstream connected-scan contract missing')
    receipt=json.loads((prior/'verification.json').read_text())
    if (receipt.get('status')!='PASS_FC_HOST_REPLAY' or
        receipt.get('reference_change')!='d9254280a43ec5135228539680534bad29aa5bf1' or
        receipt.get('system110')!=SYSTEM or receipt.get('system101')!='c19de4b5e850b762a1ce3d471b4d2b8133ddfad8' or
        receipt.get('after',{}).get('mismatches')!=0 or
        receipt.get('output_digests')!={k:INPUTS[k] for k in ('WifiDp.h','Sm8750Wifi.cpp','WifiHtVht.h')}):
        p.error('requires complete previous FC telemetry stage')
    if any(p.is_symlink() for p in (prior/'wifi').rglob('*')):
        p.error('direct generated source tree required (no symlinks)')
    driver=prior/DRIVER
    cpp,names=adapt(driver)
    with tempfile.TemporaryDirectory(prefix='tm110-scans-') as tmp:
        work=Path(tmp)
        sp.run([sys.executable,'-B',driver.parent/'board-header.py',prior/'wifi/y700-macos/boards/erhai/board.toml',
                work/'ErhaiWifiBoard.h'],check=True)
        # Keep the historical R1/R2 replay's transitive PHY header exactly
        # as it was before the separate R51 telemetry correction.
        historical=prior/'historical-host-fixtures'/'WifiHtVht.h'
        if historical.is_symlink() or sha(historical)!='15718c881f181977d72666be0500c4ab2ed8501983402143bbddebd0223a446d':
            raise ValueError('missing exact historical FC PHY dependency')
        historicalDriver=work/'historical-driver'
        shutil.copytree(driver,historicalDriver)
        shutil.copyfile(historical,historicalDriver/'WifiHtVht.h')
        before=exercise(historicalDriver,(driver/'Sm8750Wifi.cpp').read_text(),(driver/'WifiNameScan.h').read_text(),work,'old')
        previous=exercise(historicalDriver,*adapt(driver,historical=True),work,'c475cf2')
        after=exercise(driver,cpp,names,work,'new')
        if (previous['terminal_mismatches'],previous['wrap_mismatches'],previous['other_mismatches'])!=(6,40,0):
            raise RuntimeError('historical 1.1 regression population changed')
        if (after['terminal_checks'],after['wrap_checks'])!=(27,108):
            raise RuntimeError('new Wi-Fi regression population changed')
        probe=work/'drift';probe.mkdir()
        for key in INPUTS:shutil.copyfile(driver/key,probe/key)
        adapt(probe)
        rejected=0
        for key in INPUTS:
            target=probe/key;raw=target.read_bytes();target.write_bytes(raw+b'\n// stale stage')
            try:adapt(probe)
            except ValueError:rejected+=1
            else:raise RuntimeError('accepted stale scan source: '+key)
            target.write_bytes(raw)
    if not before['mismatches'] or after['mismatches'] or after['checks']!=before['checks']:
        raise RuntimeError('FC scan lifecycle differential failed: '+str((before,after)))
    out.mkdir();shutil.copytree(prior/'wifi',out/'wifi')
    candidate=out/DRIVER
    (candidate/'Sm8750Wifi.cpp').write_text(cpp)
    (candidate/'WifiNameScan.h').write_text(names)
    result=dict(status='PASS_FC_HOST_REPLAY',reference_change=REF,system=SYSTEM,before=before,historical_c475cf2=previous,after=after,input_digests=INPUTS,drift_rejections=rejected,
                output_digests={k:sha(candidate/k) for k in INPUTS},historical_phy_sha256=sha(historical),hardware=False,network=False,Apple80211_runtime=False,
                scope='ordinary FC worker scan callbacks and portable lifetime/state logic',
                preserved='FC liveScanTurn body and initial/idle/signal arms unchanged; full associated requested scan ages results and keeps current BSSID',
                unresolved='No proof against events delayed across two scanId reuses; only first matching terminal event is accepted.',
                sanitizers=['address','undefined'],leak_check=False)
    (out/'verification.json').write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps(result,indent=2))
if __name__=='__main__':main()
