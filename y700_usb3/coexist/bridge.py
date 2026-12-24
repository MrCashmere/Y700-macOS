# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Derive and adapt a new temporary DP source tree. Never edit the base drivers."""
from pathlib import Path
import subprocess
import sys

HERE = Path(__file__).resolve().parent
work = Path(sys.argv[1]).resolve()
if not work.is_dir() or any(work.iterdir()):
    raise SystemExit('expected an empty build directory')
subprocess.run([sys.executable, '-B', HERE.parents[1] / 'y700_dp/prepare.py', work],
               cwd=work, check=True)
dp = work/'drivers/soc/dp'


def change(name, edits):
    path = dp/name
    text = path.read_text()
    for old, new in edits:
        if text.count(old) != 1:
            raise RuntimeError('unexpected DP source at ' + old[:64])
        text = text.replace(old,new)
    path.write_text(text)


# Never probe AUX again for audio, and do not expose an EDID after a failed
# training or stream activation. The cache belongs to the bridge, not a stack.
change('DpHotplug.h', [
    ('  DpHotplug() = default;', '''  DpHotplug() = default;
  template <class Io> bool healthyIrq(Io &io) {
    return status_ == DpHotplugStatus::Active && readIrq(io) && lastIrq_.linkHealthy &&
           (!caps_.hasSinkCount() || (lastIrq_.sinkCount == 1 && !lastIrq_.downstreamChanged));
  }
  const uint8_t *audioEdid(size_t &n) const {
    n = status_ == DpHotplugStatus::Active ? audioBytes_ : 0;
    return n ? audioEdid_ : nullptr;
  }'''),
    ('  Probe probe_{};', '''  Probe probe_{};
  uint8_t audioEdid_[kEdidMaxBytes]{};
  size_t audioBytes_ = 0;'''),
    ('    link_ = training.link;', '''    for (size_t i=0;i<length;++i) audioEdid_[i]=bytes[i];
    audioBytes_=length;
    link_ = training.link;''')
])
change('Sm8750DpBridge.h', [
    ('#include "DpHotplug.h"', '#include "DpHotplug.h"\n#include "Shared.h"'),
    ('    void bindEpoch(', '''    void bindShared(const y700dock::Permit &permit) {
        fPermit=&permit;
        fVideoTicket=permit.display;
    }
    const uint8_t *audioEdid(size_t &n) const {return fHotplug.audioEdid(n);}
    bool healthyIrq() {return sameConnection() && fLinkUp && fHotplug.healthyIrq(fIo);}
    void bindEpoch('''),
    ('    bool fQmpComConfigured = false;', '''    const y700dock::Permit *fPermit=nullptr;
    uint64_t fVideoTicket=0;
    bool fBorrowed=false;
    bool fQmpComConfigured = false;''')
])
change('Sm8750DpBridge.cpp', [
    ('    if (!qmpPowerUp()) {', '''    fBorrowed=plan.usb3;
    if (fBorrowed && (!fPermit || plan.lanes!=2 || plan.qmpMode!=kHwQmpModeUsb3Dp ||
        !fPermit->allows(fVideoTicket,port.pin,port.orientation))) return false;
    if (!qmpPowerUp()) {'''),
    ('!y700dp::phyPower(power)', '''(!fBorrowed && !y700dp::phyPower(power))'''),
    ('    fSavedDispAux = rd(fDispCc, kCcDpAux);', '''    if (fBorrowed) {
        const auto domain=rd(fGcc,kHwGccUsb3PhyGdsc);
        const auto ref=power.tcsrUsb3();
        if (ref==~0u || !(ref&1) || !(domain&sm8750hw::kGdscPwrOn) ||
            (domain&sm8750hw::kGdscSwCollapse) ||
            (fSavedAux&0x80000001u)!=1 || (fSavedComAux&0x80000001u)!=1) return false;
    }
    fSavedDispAux = rd(fDispCc, kCcDpAux);'''),
    ('    if (!branchOn(fGcc, kHwGccUsb3PhyAux) || !branchOn(fGcc, kHwGccUsb3PhyComAux)) return false;',
     '''    if (!fBorrowed && (!branchOn(fGcc, kHwGccUsb3PhyAux) ||
                       !branchOn(fGcc, kHwGccUsb3PhyComAux))) return false;'''),
    ('    fSavedMode = rd(fQmp, kHwComPhyMode);', '''    if (fBorrowed) {
        if (!fPermit || !fPermit->allows(fVideoTicket,port.pin,port.orientation) ||
            !y700dock::mixedCom([this](uint32_t off){return rd(fQmp,off);},port.orientation+1))
            return false;
        fQmpComConfigured=true;
        return true;
    }
    fSavedMode = rd(fQmp, kHwComPhyMode);'''),
    ('        } else if (fQmpComConfigured && fQmp) {',
     '        } else if (!fBorrowed && fQmpComConfigured && fQmp) {'),
    ('            gate(fGcc, kHwGccUsb3PhyComAux, fSavedComAux);',
     '            if (!fBorrowed) gate(fGcc, kHwGccUsb3PhyComAux, fSavedComAux);'),
    ('            gate(fGcc, kHwGccUsb3PhyAux, fSavedAux);',
     '            if (!fBorrowed) gate(fGcc, kHwGccUsb3PhyAux, fSavedAux);'),
    ('    fQmpComConfigured = false;', '''    fBorrowed=false;
    fPermit=nullptr;
    fVideoTicket=0;
    fQmpComConfigured = false;''')
])
