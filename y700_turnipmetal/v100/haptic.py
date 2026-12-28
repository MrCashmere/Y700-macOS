# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Restrict FC failure retries; no donor transport or waveform, no automatic pulses."""
import shutil
from keyboard import edit


def stage(root,here,folder):
    folder.mkdir()
    for n in ('Aw86937.h','pulse.cpp'): shutil.copyfile(root/'y700_haptics'/n,folder/n)
    shutil.copyfile(here/'HapticRetry.h',folder/'HapticRetry.h')
    chip=folder/'Aw86937.h'; h=chip.read_text()
    h=edit(h,'    unsigned observed = 0;', '    unsigned observed = 0;\n    unsigned cleanObserved = 0;')
    h=edit(h,'        observed = fault = 0;', '        cleanObserved = observed = fault = 0;')
    h=edit(h,'                io.reset(i);\n                ok = false;\n            }',
           '                io.reset(i);\n                ok = false;\n            } else if ((observed & (1u<<i)) && !(fault & (0xffu<<(8*i)))) cleanObserved |= 1u<<i;')
    h=edit(h,'        if (!ok) warm &= ~mask;', '        if (!ok) warm &= ~(mask & ~cleanObserved);')
    chip.write_text(h)
    p=folder/'pulse.cpp';s=p.read_text()
    s=edit(s,'#include "Aw86937.h"', '#include "Aw86937.h"\n#include "HapticRetry.h"\nextern "C" uint64_t mach_absolute_time();\nextern "C" void absolutetime_to_nanoseconds(uint64_t,uint64_t *);')
    s=edit(s,'static unsigned active;', '''static unsigned active;
static y700retry::Gate retry;
static uint64_t retryMs() {
    uint64_t ns=0;
    absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
    return ns / 1000000ULL;
}''')
    s=edit(s,'        pair.warm &= ~mask;', '''        if (!transport.allowed() || (pair.cleanObserved&mask)==mask) pair.cleanObserved=0;
        pair.cleanObserved &= ~transport.released;
        pair.warm &= ~(mask & ~pair.cleanObserved);''')
    s=edit(s,'    pair.observed = pair.fault = 0;\n    bool ok = run(mask);', '''    pair.cleanObserved = pair.observed = pair.fault = 0;
    if (!retry.may(mask,retryMs())) { __atomic_store_n(&active,0u,__ATOMIC_RELEASE); return 0; }
    bool ok = run(mask);
    retry.finish(mask,pair.cleanObserved,ok,retryMs());''')
    p.write_text(s);return (chip,p)
