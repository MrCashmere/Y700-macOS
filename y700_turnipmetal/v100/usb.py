# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Port the 1.0 pending-off cancellation without replacing FC's UsbSleep policy."""
import subprocess as sp
import io
import json
import shutil
import tarfile
from tempfile import TemporaryDirectory
import strictlog
from pathlib import Path

D=Path('drivers/soc/usb/Sm8750Dwc3')
HEAD='7fd1e81b41c9795f7cb82776fdac843db0c66813'


def local(root,name):
    return sp.check_output(['git','--no-replace-objects','-C',root,'show',HEAD+':y700-macos/'+str(D/name)]).decode()


def once(text,old,new):
    if text.count(old)!=1: raise ValueError('unexpected fixed USB source')
    return text.replace(old,new)


def stage(root,s,out):
    # Actual full public FC DWC3 source plus its original fixtures, no
    # device log/cache contents. Keep this subtree separate from the other port.
    with TemporaryDirectory(prefix='fc-dwc3-src-') as tmp:
        data=sp.check_output(['git','--no-replace-objects','-C',root,'archive',HEAD,'--','y700-macos/'+str(D)])
        with tarfile.open(fileobj=io.BytesIO(data)) as arc:arc.extractall(tmp,filter='data')
        shutil.copytree(Path(tmp)/'y700-macos'/D,out)
    unit='Sm8750Dwc3.cpp'
    board=local(root,unit)
    soc=(s/D/unit).read_text()
    old='if (gSleep.state() == SleepState::awake) {   // the power tree\'s first on\n'
    contract='if (gSleep.state() == SleepState::awake) {   // the power tree\'s first on, or an off the USB thread has not come to\n    gSleepAsk = kAskNone;\n'
    if soc.count(contract)!=1: raise ValueError('upstream on/off contract changed')
    # Preserve FC's three-argument keep/configured/IRQ behavior (not the
    # OnePlus one-argument off(), tuning, owner or port mapping).
    result=once(board,old,contract)
    # The existing authorised log relay already reads both cursor and
    # bounded size; add the gap evidence, never change relay access/contents.
    result=once(result,'gLog.cur.sync(gLog.start(), nowNs() / 1000);',
                       'gLog.cur.sync(gLog.start(), gLog.size(), nowNs() / 1000);')
    (out/unit).write_text(result)
    p=out/'LogCursor.h';s=p.read_text()
    s=once(s,'  static constexpr uint64_t kSettleUs = 1000;',
             '  static constexpr uint64_t kGapUs = 2000000; // twice the reader backstop\n  static constexpr uint64_t kSettleUs = 1000;')
    s=once(s,'  uint64_t pending = 0, pendingAtUs = 0;','  uint64_t pending = 0, pendingAtUs = 0, syncedAtUs = 0;')
    s=once(s,'    pendingAtUs = nowUs;\n  }','    pendingAtUs = syncedAtUs = nowUs;\n  }')
    s=once(s,'  void sync(uint32_t start, uint64_t nowUs)','  void sync(uint32_t start, uint32_t size, uint64_t nowUs)')
    s=once(s,'''    const uint32_t ahead = (start + cap - lastStart) % cap;
    if (ahead && ahead <= cap - backLimit()) {
      written += ahead;
      lastStart = start;
    } else if (ahead) {
      ++backSteps;
    }''',
        '''    const bool retreat = nowUs < syncedAtUs;
    const bool gap = !retreat && nowUs - syncedAtUs > kGapUs;
    syncedAtUs = nowUs;
    if (size < cap) {
      // Before a pstore ring fills, retained size is an absolute bound.
      // The size and start are separate header reads: accept only coherent,
      // nondecreasing progress. A late partial writer after a long gap is
      // never proof of wrap, and must not expose unwritten ring bytes.
      if (written < cap && size >= written && index(size) == start) {
        written = size;
        lastStart = start;
      } else if (start != lastStart || size != written) {
        ++backSteps;
      }
    } else {
      const uint32_t ahead = (start + cap - lastStart) % cap;
      if (ahead && (gap || ahead <= cap - backLimit())) {
        written += ahead;
        lastStart = start;
      } else if (ahead) {
        ++backSteps;
      }
    }''')
    s=once(s,'    if (nowUs - pendingAtUs >= kSettleUs) {',
        '''    // A full ring after the backstop gap proves at least one lap only
    // if we had not yet observed a complete ring. With a full ring even
    // a late writer can resemble wrap; gap recovery is an estimate, not an
    // exact lost-byte count. Equal indices never prove additional laps.
    if (gap && size >= cap && written < cap) written += cap;
    if (retreat) { pending = written; pendingAtUs = nowUs; return; }
    if (nowUs >= pendingAtUs && nowUs - pendingAtUs >= kSettleUs) {''')
    p.write_text(s)
    p=out/'tests/log_cursor_host.cpp';s=p.read_text().replace('c.sync(r.start,','c.sync(r.start, r.size,')
    for a,b in [('c.sync(4000, 2000)','c.sync(4000, 4000, 2000)'),
       ('c.sync(3900, 4000)','c.sync(3900, 3900, 4000)'),
       ('c.sync(4000 + 1000, 6000)','c.sync(4000 + 1000, 5000, 6000)'),
       ('none.sync(10, 10)','none.sync(10, 10, 10)')]:s=once(s,a,b)
    s=once(s,'int main()\n{',Path(__file__).with_name('usb-log-gap.inc').read_text()+'\nint main()\n{\n  testFcGapAndClockReset();')
    p.write_text(s)
    return out/unit


def exercise(root,s,out,folder,cxx):
    src=(out/'Sm8750Dwc3.cpp').read_text()
    start=src.index('enum : uint32_t { kAskNone')
    end=src.index('\n',src.index('uint32_t gSleepAsk',start))
    method=src.index('IOReturn Sm8750Dwc3::setPowerState(')
    endfn=src.index('\n}',method)+2
    (folder/'usb-sleep-ask.inc').write_text(src[start:end]+'\n'+src[method:endfn]+'\n')
    test=(s/D/'tests/usb_sleep_ask_host.cpp').read_text()
    # Three FC inputs, with no configured gadget or IRQ in this scenario.
    test=once(test,'gSleep.off(true);','gSleep.off(true, false, false);')
    (folder/'ask.cpp').write_text(test)
    flags=['-std=c++20','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all']
    sp.run([cxx,*flags,'-I',folder,'-I',out,folder/'ask.cpp','-o',folder/'ask'],check=True)
    results={'sleep-ask':strictlog.execute([folder/'ask'],folder/'usb-sleep-ask.log')}
    sp.run([cxx,*flags,'-I',out,out/'tests/log_cursor_host.cpp','-o',folder/'usb-log-cursor'],check=True)
    results['log-cursor']=strictlog.execute([folder/'usb-log-cursor'],folder/'usb-log-cursor.log')
    (folder/'usb-candidate-results.json').write_text(json.dumps(results,indent=2)+'\n')
    if any(x['status']!='PASS' for x in results.values()):raise RuntimeError('FC DWC3 source model failed')
