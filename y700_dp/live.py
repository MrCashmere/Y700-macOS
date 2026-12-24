# SPDX-License-Identifier: GPL-2.0-only
"""Bind the DSC overlay to the resident DP worker and its existing mappings."""
from pathlib import Path
import sys

dp = Path(sys.argv[1])/'drivers/soc/dp'


def change(name, old, new):
    p = dp/name
    s = p.read_text()
    if s.count(old) != 1:
        raise ValueError(name + ': ' + old)
    p.write_text(s.replace(old, new))


# A warm hand-off that cannot be borrowed still uses the original DP probe.
change('Sm8750DpBridge.cpp', 'fBorrowed=plan.usb3;', 'fBorrowed=plan.usb3 && fPermit;')
change('Sm8750DpBridge.h', '    bool init();', '''    bool init();
    bool clocked() const {return fMapped && fDp && fPixelClockOn && fLinkClocksOn;}
    bool compressed() const {return fDsc.fec && fStreamOn;}
    bool displayReady();
    uint32_t dockRead(uint64_t);
    void dockWrite(uint64_t,uint32_t);''')
change('Sm8750DpBridge.cpp', 'bool DpBridge::qmpPowerUp()', '''#include "DockRegisters.inc"
bool DpBridge::qmpPowerUp()''')
# The board reserves the external DCE under the scanout lock. The existing
# Pair::enable checks all CTLs again immediately before the first write.
change('Sm8750DpOut.h', 'bool start(', '''bool reservePair(uint64_t ticket);
void releasePair();
bool start(''')
change('Sm8750DpOut.cpp', 'bool start(const sm8750dp::DpExternalTiming &timing,bool compressed)', '''
static uint64_t reservation;
bool reservePair(uint64_t ticket)
{
    if (!ticket) return false;
    if (!gLock) gLock=IOLockAlloc();
    if (!gLock) return false;
    IOLockLock(gLock);
    if (!reservation && ensureMappedLocked() && gPair.idle()) reservation=ticket;
    const bool ok=reservation==ticket;
    IOLockUnlock(gLock);
    return ok;
}
void releasePair()
{
    if (!gLock) return;
    IOLockLock(gLock);
    if (!gTouched && !gPair.owned) reservation=0;
    IOLockUnlock(gLock);
}
bool start(const sm8750dp::DpExternalTiming &timing,bool compressed)''')
change('Sm8750DpOut.cpp','(!compressed || timing==qhd8::target)',
       '(!compressed || (reservation && timing==qhd8::target))')
