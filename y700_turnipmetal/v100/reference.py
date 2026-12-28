# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Independent safe upstream/FC reference lanes, not board integration evidence.

Only reviewed, software-only tests are executed. Other entries remain visible in
the inventory, including private-input, system build, auth and device tests.
"""
from concurrent.futures import ThreadPoolExecutor, as_completed
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess as sp
import tomllib
import strictlog

HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[1]
PINS=tomllib.loads((HERE/'inputs.toml').read_text())
FC='7fd1e81b41c9795f7cb82776fdac843db0c66813'
# These are model, parser, arithmetic, queue, or host mock suites. Do not
# automatically broaden execution by matching new upstream names/prefixes.
SAFE=set('''
touch-stylus touch-pen-events touch-native touch-irq touch-wake touch-display-sync touch-screen touch-spi-timing touch-protocol
input-buttons pmic-irq touch-keys osk-policy
bluetooth-hci-shim bluetooth-h4-att-mtu-replay bluetooth-h4-decoder-replay bluetooth-uart-irq bluetooth-host bluetooth-sleep-resume bluetooth-bringup
wifi-datapath wifi-en0 wifi-pcie-sleep wifi-airlink
camera camera-extension-isp camera-focus
audio-data-source audio-output-volume audio-speaker-route audio-gpr audio-audioreach audio-sequence audio-control-wire audio-device-timing audio-aw88261-sysst audio-recovery audio-playback
dp-d0 dp-wcd-port dp-d6-handoff dp-edid-aux-stress display-swap-timeline
gpu-sm8750-power gpu-sm8750-rpmh gpu-bin-selection gpu-opp-policy gpu-idle gpu-ceiling gpu-sysctl gpu-hang-recovery gpu-cold-recovery
power-battmgr power-wire power-charge power-smc power-wired power-erhai-gauge power-reserve power-telemetry power-source power-seam power-ucsi-contract power-ucsi-init power-pen-link
sensors-lifecycle sensors-als-stream sensors-condition-watch sensors-rotate-host sensors-core-host thermal-channels thermal-envelope-governor
ufs-root-publication ufs-sleep-clocks ufs-async-queue ufs-reset ufs-auto-hibern8 ufs-coherent-dma
usb-acm-rx usb-ncm usb-handoff usb-log-cursor usb-idle usb-sleep usb-host-lifecycle usb-host-dock-power usb-host-port-notification usb-host-trace usb-host-nub-interrupt usb-host-session usb-host-lpm-ucsi usb-host-common-irq usb-host-xhci-reg64
video-service-info video-bringup video-zerocopy video-encode video-irq
keyboard-cover-state keyboard-gestures keyboard-native-trackpad keyboard-ble keyboard-layout keyboard-touchpad-wire
erhai-backlight erhai-pen-charger pen-session pump-session pump-cpu-hold adsp-trace adsp-observe adsp-glink-return adsp-ports
kernel-llcc-island kernel-rpmh-cache kernel-ipcc-s2idle kernel-pdc-wake kernel-sched-clutch-interactivity kernel-cpuidle-level kernel-pm-wake-cancel sleep-forensics
'''.split())


def git(path,*argv):
    return sp.check_output(['git','--no-replace-objects','-C',path,*argv]).decode().strip()


def plan(root,scope):
    rows=[]
    f=root/'tests/host-tests.toml'
    for q in tomllib.loads(f.read_text())['test']:
        n=q['name']
        run=q['run']
        requested=q.get('needs',[])
        status='PENDING' if n in SAFE and not requested else 'NOT_RUN'
        # Never guess a replacement for an external input, including kernel
        # collections and firmware; paired GPU lanes have their own runner.
        reason='' if status=='PENDING' else ('requires '+', '.join(requested) if requested else 'outside reviewed hardware-model list')
        rows.append(dict(scope=scope,name=n,status=status,reason=reason,recipe=run,recipe_sha256=hashlib.sha256(run.encode()).hexdigest()))
    return rows


def task(row,root,out):
    name=row['scope']+'--'+row['name']
    placed=out/name; placed.mkdir()
    env=dict(os.environ,OUT=str(placed),PYTHONDONTWRITEBYTECODE='1',GIT_ALLOW_PROTOCOL='')
    # ASan and UBSan stay enabled; never silently mark an unavailable LSan as
    # passed. Caller selects detect_leaks=0 only on ptrace-limited environments.
    result=strictlog.execute(['bash','-eo','pipefail','-c',row['recipe']],out/(name+'.log'),env=env,cwd=root,timeout=420)
    row.update(result)
    row['reason']='' if result['status']=='PASS' else 'inspect retained suite log'
    row['log_sha256']=hashlib.sha256((out/(name+'.log')).read_bytes()).hexdigest()
    if row['status']=='PASS' and (out/(name+'.log')).stat().st_size==0:
        row['note']='assertion program produced no stdout; exit checked'
    return row


def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--system',required=True,type=Path)
    ap.add_argument('--out',required=True,type=Path)
    ap.add_argument('--jobs',type=int,choices=(1,2,3,4),default=2)
    ap.add_argument('--only',nargs='+',help='limit this run to explicitly selected reviewed suites')
    a=ap.parse_args()
    if a.only and not set(a.only)<=SAFE: raise ValueError('unknown or unreviewed suite')
    s=a.system.resolve()
    if git(s,'rev-parse','HEAD')!=PINS['system']['commit'] or git(s,'status','--porcelain'):
        raise ValueError('reference system must be the clean fixed commit')
    if git(ROOT,'diff',FC,'--','y700-macos') or git(ROOT,'status','--porcelain','--','y700-macos'):
        raise ValueError('FC base source is not the fixed version')
    roots={'oneplus-reference':s,'fc-vendored-reference':ROOT/'y700-macos'}
    rows=[r for scope,rpath in roots.items() for r in plan(rpath,scope)]
    if a.only:
        for r in rows:
            if r['status']=='PENDING' and r['name'] not in a.only:
                r.update(status='NOT_RUN',reason='outside this explicit rerun')
    out=a.out.resolve();out.mkdir(parents=True,exist_ok=False)
    def record():
        (out/'reference.json').write_text(json.dumps({
             'status':'source-specific reference only: not the staged candidate or real device',
             'system':PINS['system']['commit'],'fc':FC,
             'lsan':'not claimed; see invocation and log environment',
             'asopts':os.environ.get('ASAN_OPTIONS',''),'rows':rows},indent=2)+'\n')
    record()
    with ThreadPoolExecutor(a.jobs) as pool:
        pending=[pool.submit(task,r,roots[r['scope']],out) for r in rows if r['status']=='PENDING']
        for f in as_completed(pending):
            r=f.result()
            print(r['scope'],r['name'],r['status'],r['exit'],r['sanitizer_lines'],r['seconds'],flush=True)
            record()
    failed=[r['scope']+'/'+r['name'] for r in rows if r['status'] in ('PENDING','FAIL')]
    print('Reference lane counts (not candidate):', {k:sum(r['status']==k for r in rows) for k in ('PASS','FAIL','NOT_RUN','PENDING')},flush=True)
    if failed: raise SystemExit(1)
if __name__=='__main__':main()
