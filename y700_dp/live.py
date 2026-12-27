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

# Origin: yzddmr6/onepluspad-2pro-macos 52f840e322d59f6ef0fd5ef60d662be60600b6f6, drivers/soc/dp/DpSource.h.
# Only the TurnipMetal bridge has restoreReady() and a deferred stop on clock loss.
# The FSA check may sleep. Check the epoch again before touching the controller.
bridge = 'Sm8750DpBridge.cpp'
change(bridge, '    DpQmpPhySettings settings;', '''#ifdef Y700_TURNIP_DP
    const auto ready = [this] {
        return sameConnection() && !fStopPending && fQmpPowered && fQmpComConfigured &&
               (!fBorrowed || (fPermit && fPermit->allows(fVideoTicket, fPermit->pin, fOrientation))) &&
               restoreReady() && displayReady() && sameConnection();
    };
    if (!ready()) return false;
#endif
    DpQmpPhySettings settings;''')
change(bridge, '    if (fQmpPowered) {', '''    if (fQmpPowered) {
#ifdef Y700_TURNIP_DP
        if (!y700_dp_current() || !ready()) return false;
#endif''')
change(bridge, '        IOSleep(20);', '''        IOSleep(20);
#ifdef Y700_TURNIP_DP
        if (!y700_dp_current() || !ready()) return false;
#endif''')

# A PLL poll can outlive the clock vote. Its timeout diagnostics also
# read the PHY. Leave the original poll limits and delays in place.
poll = '        if (delayUs >= 200 && !sameConnection()) return false;'
change(bridge, poll, poll + """
#ifdef Y700_TURNIP_DP
        if (base == fQmp && (!fQmpPowered || !restoreReady())) return false;
#endif""")
for reason in ('PLL not ready', 'PHY not ready', 'PHY late init not ready'):
    note = '        note("QMP DP ' + reason + ':'
    change(bridge, note, """#ifdef Y700_TURNIP_DP
        if (!ready()) return false;
#endif
""" + note)
change(bridge, '    IODelay(2000);', """    IODelay(2000);
#ifdef Y700_TURNIP_DP
    if (!ready()) return false;
#endif""")

# TrainAttempt still retires its pattern via AUX after a failed drive change.
# Both submission and the error interrupt clear write the QMP window.
change(bridge, '    uint32_t status = rd(fDp, kAhbIntrStatus);', """#ifdef Y700_TURNIP_DP
    if (!sameConnection() || !fQmpPowered || !restoreReady()) return DpAuxStatus::IoError;
#endif
    uint32_t status = rd(fDp, kAhbIntrStatus);""")
change(bridge, '    if (bits & kHwIntrAuxError) {', """    if (bits & kHwIntrAuxError) {
#ifdef Y700_TURNIP_DP
        if (!sameConnection() || !restoreReady()) return DpAuxStatus::IoError;
#endif""")

# Origin: yzddmr6/onepluspad-2pro-macos db5ddb4f0ecd15ea659d88d6f4327ac43b6b094c, drivers/soc/dp/DpSource.h.
# Each E-DDC attempt must include its segment and offset. A lost reply may
# already have advanced the sink. Keep the existing DpHotplug chunk budget.
change(bridge, '        if (status == DpAuxStatus::Ack) return status;', '''        if (status == DpAuxStatus::Ack) return status;
        if (!native) break;''')
# Classify only the current I2C data reply. An unrelated I/O error, NACK
# or PLL loss is not evidence that a new EDID transaction could help.
change(bridge, '    if (bits & ~kHwIntrAuxDone) return DpAuxStatus::IoError;',
       '''    if (!native && read && (bits & ~kHwIntrAuxDone) == kHwIntrWrongCnt)
        return DpAuxStatus::ShortTransfer;
    if (bits & ~kHwIntrAuxDone) return DpAuxStatus::IoError;''')
change('Sm8750DpBridge.h', '        bool allowDsc() const {', '''        bool retryEdid(sm8750dp::DpAuxStatus reply) const {
            using Status = sm8750dp::DpAuxStatus;
            return (reply == Status::ShortTransfer || reply == Status::Timeout || reply == Status::Defer) &&
                   bridge->sameConnection() && y700_dp_current() && bridge->sameConnection();
        }
        bool allowDsc() const {''')
change('DpHotplug.h',
       '        if (attempt == kDpEdidAuxAttempts || (reply != DpAuxStatus::Defer && reply != DpAuxStatus::Timeout))',
       '''        if (attempt == kDpEdidAuxAttempts) return DpHotplugStatus::EdidAuxError;
        if constexpr (requires { io.retryEdid(reply); }) {
          if (!io.retryEdid(reply)) return DpHotplugStatus::EdidAuxError;
        } else if (reply != DpAuxStatus::Defer && reply != DpAuxStatus::Timeout)''')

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
