#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""64-bit ordinary FC Wi-Fi traffic statistics; source-only, no networking."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess as sp
import sys
import tempfile
import shutil

HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[2] if len(HERE.parents)>2 else Path('/invalid')
SYSTEM_101='c19de4b5e850b762a1ce3d471b4d2b8133ddfad8'
SYSTEM_110='7e6ee045c7da64aacc8f24fb7ec8e6a7ea2e34e0'
PRE={
    'WifiDp.h':'c8e174907f390066f52b9e538a2a6c370ce0db929e6dbc67487fc9e46538da39',
    'WifiHtVht.h':'15718c881f181977d72666be0500c4ab2ed8501983402143bbddebd0223a446d',
    'Sm8750Wifi.cpp':'00f00db6fddebde3c15b3ec67865c0df05c878a03cff176230c6eb1937e8dd06',
}
UP_CHANGE='d9254280a43ec5135228539680534bad29aa5bf1'
OLD_RATE='''struct RateWindow {
  uint64_t at = 0;
  uint32_t rxBytes = 0, txBytes = 0, rxFrames = 0, txFrames = 0, txAcked = 0, txNotAcked = 0;
};'''
NEW_RATE='''// Data path and its status are owned by the ladder thread (WifiDp.h).
// Byte counter widening inspired by percyHu1997, upstream d925428. The FC
// window rejects stale timestamps before changing its previous observation.
struct RateWindow {
  uint64_t at = 0, rxBytes = 0, txBytes = 0;
  uint32_t rxFrames = 0, txFrames = 0, txAcked = 0, txNotAcked = 0;
  bool valid = false;
};
struct RateInterval {
  uint64_t ms = 0;
  uint32_t rx = 0, tx = 0, rxFrames = 0, txFrames = 0, txAcked = 0, txNotAcked = 0;
};
// Compute floor(bytes*8/ms) without 64-bit overflow or target-specific
// 128-bit division; saturate the existing uint32_t logging contract.
static uint32_t rateKbps(uint64_t bytes, uint64_t ms)
{
  if (!ms) return 0;
  uint64_t whole = bytes / ms, rem = bytes % ms;
  if (whole > UINT32_MAX / 8u) return UINT32_MAX;
  uint32_t fraction = 0;
  for (unsigned bit = 0; bit < 3; ++bit) {
    fraction <<= 1;
    if (rem >= ms - rem) {
      rem -= ms - rem;
      ++fraction;
    } else
      rem += rem;
  }
  return uint32_t(whole * 8 + fraction);
}
static RateInterval rateObserve(RateWindow &window, const DpStats &st, uint64_t now)
{
  if (window.valid && now <= window.at) return {}; // stale or duplicate observation
  RateInterval result;
  if (window.valid && st.rxBytes >= window.rxBytes && st.txBytes >= window.txBytes &&
      st.rxFrames >= window.rxFrames && st.txFrames >= window.txFrames &&
      st.txAcked >= window.txAcked && st.txNotAcked >= window.txNotAcked) {
    result.ms = now - window.at;
    result.rx = rateKbps(st.rxBytes - window.rxBytes, result.ms);
    result.tx = rateKbps(st.txBytes - window.txBytes, result.ms);
    result.rxFrames = st.rxFrames - window.rxFrames;
    result.txFrames = st.txFrames - window.txFrames;
    result.txAcked = st.txAcked - window.txAcked;
    result.txNotAcked = st.txNotAcked - window.txNotAcked;
  }
  // A fresh observation after any counter decrease establishes a baseline.
  // A uint32_t frame-count wrap likewise suppresses one interval; byte totals
  // stay full width. renew(gRates) on the original restart path clears valid.
  window = {now, st.rxBytes, st.txBytes, st.rxFrames, st.txFrames, st.txAcked, st.txNotAcked, true};
  return result;
}'''
def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()
def one(text,old,new):
    if text.count(old)!=1:raise ValueError('FC Wi-Fi source drift: '+old[:80])
    return text.replace(old,new)
def adapt(driver):
    for f,want in PRE.items():
        p=driver/f
        if p.is_symlink() or sha(p)!=want:raise ValueError('incorrect generated FC Wi-Fi source: '+f)
    h=driver/'WifiDp.h';p=driver/'Sm8750Wifi.cpp'
    header=one(h.read_text(),'  uint32_t rxEntries = 0, rxFrames = 0, rxEapol = 0, rxBytes = 0,','  uint64_t rxBytes = 0;\n  uint32_t rxEntries = 0, rxFrames = 0, rxEapol = 0,')
    header=one(header,'  uint32_t txFrames = 0, txBytes = 0,','  uint64_t txBytes = 0;\n  uint32_t txFrames = 0,')
    old=p.read_text()
    cpp=one(old,OLD_RATE,NEW_RATE)
    a=cpp.index('  // (a counter below its last value:',cpp.index('void level8Rates('))
    b=cpp.index('  const VdevCounters &v',a)
    piece=cpp[a:b]
    q=piece[piece.index('    note('):piece.index('  gRates.at = now;')]
    q=q.replace('(unsigned long long)ms','(unsigned long long)rate.ms')
    for a1,b1 in [('kbps(st.rxBytes - gRates.rxBytes)','rate.rx'),('kbps(st.txBytes - gRates.txBytes)','rate.tx'),
                  *[(f'st.{k} - gRates.{k}',f'rate.{k}') for k in ('rxFrames','txFrames','txAcked','txNotAcked')]]:
        q=one(q,a1,b1)
    cpp=one(cpp,piece,'  const RateInterval rate = rateObserve(gRates, st, now);\n  if (rate.ms)\n'+q)
    cpp=one(cpp,'received %u entries, %u frames (%u bytes)', 'received %u entries, %u frames (%llu bytes)')
    cpp=one(cpp,'st.rxEntries, st.rxFrames, st.rxBytes,','st.rxEntries, st.rxFrames, (unsigned long long)st.rxBytes,')
    cpp=one(cpp,'sent %u frames (%u bytes,','sent %u frames (%llu bytes,')
    cpp=one(cpp,'st.txFrames, st.txBytes,','st.txFrames, (unsigned long long)st.txBytes,')
    # Nothing touching frame ownership, copies, filtering, keys, firmware or
    # worker scheduling is rewritten. The input/output increment statements
    # are exactly unchanged.
    for marker in ('dp.st.rxBytes += length;', 'dp.st.txBytes += length;'):
        if h.read_text().count(marker)!=1 or header.count(marker)!=1:raise ValueError('counter writer drift')
    return header,cpp
def adapt_phy_metrics(driver):
    # R51: wmiParseBeacon preserves supported and extended rates in IE order.
    # Select the greatest usable legacy data rate, not the last byte.
    # Ignore membership selectors; retain the original integer Mbps ABI and
    # unknown/absent-rate fallback, including legitimate 2.4GHz CCK ceilings.
    phy=driver/'WifiHtVht.h'
    if phy.is_symlink() or sha(phy)!=PRE['WifiHtVht.h']:
        raise ValueError('incorrect generated FC Wi-Fi PHY source')
    return one(phy.read_text(),
        '  m.rateMbps = net.rateCount ? uint32_t(net.rates[net.rateCount - 1] & 0x7f) / 2u : 6u;',
        '''  uint32_t maxRate = 0;
  for (unsigned i = 0; i < net.rateCount && i < sizeof net.rates; ++i) {
    const uint32_t rate = net.rates[i] & 0x7f;
    const bool cck = rate == 2 || rate == 4 || rate == 11 || rate == 22;
    const bool ofdm = rate == 12 || rate == 18 || rate == 24 || rate == 36 ||
                      rate == 48 || rate == 72 || rate == 96 || rate == 108;
    if ((ofdm || (cck && c.phyMode == kWmiModeLegacy24)) && rate > maxRate) maxRate = rate;
  }
  m.rateMbps = maxRate ? maxRate / 2u : 6u;''')

def verify_phy_metrics(driver, header, work, candidate):
    sub=work/('phy-new' if candidate else 'phy-old');sub.mkdir()
    (sub/'WifiHtVht.h').write_text(header)
    # WifiDot11 includes WifiHtVht using a quoted path. Keep the exact
    # offer helper adjacent to the isolated new/old PHY header, so it cannot
    # accidentally import a second implementation from the parent directory.
    offer=driver/'WifiDot11.h'
    if sha(offer)!='6639b0dc8d7cfd1c47f4ad07245bcaee90ff4d46bebd85039a6ec85ea7a385e1':
        raise ValueError('unexpected generated FC association rate helper')
    shutil.copyfile(offer,sub/'WifiDot11.h')
    exe=sub/'report-host'
    flags=['-std=c++20','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all']
    if sys.platform.startswith('linux'):flags+=['-no-pie','-fno-pie']
    sp.run([os.environ.get('Y700_HOST_CXX',os.environ.get('CXX','c++')),*flags,
            '-I',sub,'-I',driver,'-I',work,HERE.parent/'audit100'/'radio51_60.cpp','-o',exe],check=True)
    r=sp.run([exe,'51'],env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0:halt_on_error=1',UBSAN_OPTIONS='halt_on_error=1'),
            text=True,capture_output=True,timeout=30)
    if r.returncode not in (0,2) or any(not ln.startswith('comparison failed line ') for ln in r.stderr.splitlines()):
        raise RuntimeError(r.stderr)
    row=json.loads(r.stdout)
    if (r.returncode==2)!=(row['mismatches']>0):raise RuntimeError('inconsistent legacy PHY replay')
    return row

def splice(cpp):
    # Real rate calculation, snapshots and note call; omit the subsequent
    # unrelated firmware-counter report. No hardware or network interaction.
    a=cpp.index('struct RateWindow {'); b=cpp.index('RateWindow gRates;',a)+len('RateWindow gRates;')
    start=cpp.index('__attribute__((noinline)) void level8Rates(')
    end=cpp.index('  const VdevCounters &v',start)
    # Isolate the two numeric aggregate status log calls; no real log or
    # client/session is read. The extra counters in the format remain zero.
    status=cpp.index('void level8Status(')
    logs=[]
    for marker in ('received %u entries, %u frames','sent %u frames ('):
        at=cpp.index(marker,status)
        first=cpp.rindex('  note(',status,at)
        last=cpp.index(');\n',at)+3
        logs.append(cpp[first:last])
    mock='void statusTotals(uint64_t now,const char *why) {\n  const DpStats &st=gDp.st;\n'+''.join(logs)+'}\n'
    return cpp[a:b]+'\n'+cpp[start:end]+'}\n'+mock
def verify(driver,header,cpp,work,candidate):
    sub=work/('new' if candidate else 'old');sub.mkdir()
    (sub/'WifiDp.h').write_text(header)
    (sub/'rates.inc').write_text(splice(cpp))
    exe=sub/'counters-host'
    flags=['-std=c++20','-O2','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
           '-fno-sanitize-recover=all','-pthread',f'-DCANDIDATE={int(candidate)}']
    if sys.platform.startswith('linux'):flags+=['-no-pie','-fno-pie']
    sp.run([os.environ.get('Y700_HOST_CXX',os.environ.get('CXX','c++')),*flags,
            '-I',sub,'-I',driver,'-I',work,HERE/'counters_host.cpp','-o',exe],check=True)
    run=sp.run([exe],env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0:halt_on_error=1',UBSAN_OPTIONS='halt_on_error=1'),
               capture_output=True,text=True,timeout=60)
    if run.stderr or run.returncode not in (0,2):raise RuntimeError('host replay failed: '+run.stderr)
    result=json.loads(run.stdout)
    if (run.returncode==2)!=(result['mismatches']>0):raise RuntimeError('inconsistent replay status')
    return result
def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--system101',type=Path,required=True)
    p.add_argument('--system110',type=Path,required=True)
    p.add_argument('--out',type=Path,required=True)
    p.add_argument('--root',type=Path,default=ROOT,help='Y700 checkout containing canonical v100 Wi-Fi stage')
    a=p.parse_args()
    root=a.root.resolve();old=a.system101.resolve();new=a.system110.resolve();out=a.out.resolve()
    if out.exists() or a.out.is_symlink() or any(out.is_relative_to(x) for x in (root,old,new)):
        p.error('new output outside inputs required')
    for path,expected in [(old,SYSTEM_101),(new,SYSTEM_110)]:
        def git(*cmd):return sp.check_output(['git','-C',path,*cmd],text=True).strip()
        if git('rev-parse','HEAD')!=expected or git('status','--porcelain'):
            p.error('fixed clean reference checkout required')
    remote=new/'drivers/soc/wifi/Sm8750Wifi/WifiDp.h'
    if ('uint64_t rxBytes = 0;' not in remote.read_text() or 'uint64_t txBytes = 0;' not in remote.read_text()):
        p.error('upstream byte counter contract changed')
    sys.path.insert(0,str(root/'y700_turnipmetal/v100'))
    import wifi_candidate
    out.mkdir()
    stage=wifi_candidate.stage(root,old,out/'wifi')
    driver=stage/'Sm8750Wifi'
    header,cpp=adapt(driver)
    phy=adapt_phy_metrics(driver)
    with tempfile.TemporaryDirectory(prefix='fc-wifi-telemetry-') as tmp:
        work=Path(tmp)
        sp.run([sys.executable,'-B',stage/'board-header.py',stage.parents[2]/'boards/erhai/board.toml',work/'ErhaiWifiBoard.h'],check=True)
        before=verify(driver,(driver/'WifiDp.h').read_text(),(driver/'Sm8750Wifi.cpp').read_text(),work,False)
        after=verify(driver,header,cpp,work,True)
        phyBefore=verify_phy_metrics(driver,(driver/'WifiHtVht.h').read_text(),work,False)
        phyAfter=verify_phy_metrics(driver,phy,work,True)
        if phyBefore['checks']!=phyAfter['checks'] or not phyBefore['mismatches'] or phyAfter['mismatches']:
            raise RuntimeError('legacy PHY reporting differential failed')
        drift=0; probe=work/'drift';probe.mkdir()
        for name in PRE:shutil.copyfile(driver/name,probe/name)
        adapt(probe)
        for name in PRE:
            f=probe/name;original=f.read_bytes();f.write_bytes(original+b'\n// source drift')
            try:adapt(probe)
            except ValueError:drift+=1
            else:raise RuntimeError('accepted stale source:'+name)
            f.write_bytes(original)
    if not before['mismatches'] or after['mismatches'] or after['checks']!=before['checks']+320000:
        raise RuntimeError('differential telemetry failed')
    (driver/'WifiDp.h').write_text(header)
    (driver/'Sm8750Wifi.cpp').write_text(cpp)
    # Preserve the exact preimage for historical *host-only* R1/R2
    # dependency replay outside the generated candidate source tree.
    fixture=out/'historical-host-fixtures'
    fixture.mkdir()
    shutil.copyfile(driver/'WifiHtVht.h',fixture/'WifiHtVht.h')
    (driver/'WifiHtVht.h').write_text(phy)
    result={'status':'PASS_FC_HOST_REPLAY','reference_change':UP_CHANGE,'system101':SYSTEM_101,'system110':SYSTEM_110,
            'before':before,'after':after,'legacy_phy_report':{'before':phyBefore,'after':phyAfter,'historical_fixture':'historical-host-fixtures/WifiHtVht.h','historical_sha256':PRE['WifiHtVht.h']},'additional_numeric_cases':80000,'additional_independent_window_checks':240000,'drift_rejections':drift,
            'input_digests':PRE,'output_digests':{k:sha(driver/k) for k in PRE},'scope':'synthetic ordinary RX/TX and exact worker rate functions',
            'hardware':False,'network':False,'sanitizers':['address','undefined'],'leak_check':False,
            'thread_scope':'independent windows only; one owner per production instance'}
    (out/'verification.json').write_text(json.dumps(result,indent=2)+'\n')
    print(json.dumps(result,indent=2))
if __name__=='__main__':main()
