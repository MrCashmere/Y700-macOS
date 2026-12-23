# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Build the host and gadget against the same platform-function ABI."""
import subprocess as sp
import sys
from board import here, repo, drivers, soc, usb, power, kernel, edit

host = soc/'usb/host/Sm8750UsbHost'

def build(w,k):
    sp.run([sys.executable,'-B',host.parent/'board-header.py',
            repo/'boards/erhai/board.toml',w/'ErhaiUsbHostBoard.h'],check=True)
    name='Sm8750UsbcContract.h'
    contract=(drivers/'common/include'/name).read_text()
    (w/name).write_text(edit(contract,'s->connector == 1 &&',
                             '(s->connector == 1 || s->connector == 2) &&'))
    s=(host/'Sm8750UsbHost.cpp').read_text()
    s=edit(s,'#include <kern/thread.h>', '#include <kern/thread.h>\nextern "C" kern_return_t clear_wait(thread_t, wait_result_t);')
    # The release RPC and its boot argument have the same spelling. Only
    # shorten the parser input, never the symbol used by callPlatformFunction.
    for arg,short in [('sm8750-usbhost-handoff','yhh'),('sm8750-usbhost-a2','yha'),
                      ('sm8750-usb-handoff','yuh')]:
        s=edit(s,'bootArg("'+arg+'"','bootArg("'+short+'"')
    s=edit(s,'#include "PortRole.h"','#include "HostLoan.h"\n#include "../y700_peripherals/DockTrace.h"')
    s=edit(s,'struct AppleWatch {','struct AppleWatch {\n  y700::DockTrace dock;')
    s=edit(s,'  w.start = w.lastLine = nowMs();','  w.dock.begin();\n  w.start = w.lastLine = nowMs();')
    s=edit(s,'  const AppleState &last = w.last;', '''  const AppleState &last = w.last;
  unsigned progress, busy;
  const uint64_t elapsed = nowMs() - w.start;
  if (w.dock.sample(elapsed,progress,busy))
    note("Y700 dock: ms=%llu devices=%u irq=%llu touch-progress=%u dispatch-busy=%u",
         (unsigned long long)elapsed, s.devices, (unsigned long long)gNubIrq.src.delivered, progress, busy);''')
    s=edit(s,'"FAILED held for boot guard", sharedDomain(false));',
             '"FAILED held for boot guard", reclaimed && sharedDomain(false));')
    s=edit(s,'      if (!dwc3Owns || !sharedDomain(diagnostic)) {','''      if (!y700LoanAvailable(gLoan)) {
        note("Y700 host: refused phase=%u latched=%u, waiting for detach", unsigned(gLoan.phase), gLoan.latched);
        rs.done(a, false);
        if (diagnostic) __atomic_store_n(&gLoanRequest, 2u, __ATOMIC_RELEASE);
      } else if (!dwc3Owns || !sharedDomain(diagnostic)) {''')
    s=edit(s,'        rs.done(a, ok);\n      }','''        rs.done(a, ok);
      } else {
        rs.done(a, false);
        if (diagnostic) __atomic_store_n(&gLoanRequest, 2u, __ATOMIC_RELEASE);
      }''')
    s=edit(s,'''      gLoan.returned(stopped, stopped, reclaimed);
      if (reclaimed) gTrace.end();
      rs.done(a, reclaimed);
      if (loanEndBars(ended)) rs.failedThisConnection = true; // not again until the partner goes away''',
           '''      y700Returned(gLoan, rs, ended, stopped, reclaimed);
      if (reclaimed) gTrace.end();''')
    path=w/'Y700Host.cpp'
    path.write_text(s)
    obj=k/'Sm8750UsbHost/Sm8750UsbHost.o'
    kernel(path,obj,[w,here,usb,host,power/'Sm8750Power',power,
                     *(drivers/'common'/p for p in ('log','smmu','rpmh','spmi','irq'))])
    for f in (obj,k/'Sm8750Dwc3/Sm8750Dwc3.o'):
        raw=f.read_bytes()
        for name in (b'sm8750-usb-handoff',b'sm8750-usb-domain',b'yuh',b'yhh'):
            if raw.count(b'\0'+name+b'\0')!=1:raise ValueError(f'{f.name}: USB ABI key {name!r}')
    print('PASS USB host and gadget share platform names, independent compact boot arguments')
