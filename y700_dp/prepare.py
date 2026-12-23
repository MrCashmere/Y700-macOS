#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Derive a TB322FC-only source tree in a fresh directory. Leave 917f843 intact."""
from pathlib import Path
from hashlib import sha256
import json
import shutil
import subprocess
import sys
from output_patch import dynamic_output
from external_patch import dynamic_external
from wide_patch import apply as wide_stream

here = Path(__file__).resolve().parent
root = here.parent / 'y700-macos'
work = Path(sys.argv[1]).resolve()
src = work / 'drivers/soc'
dp = src / 'dp'
gop = src / 'display/NativeGopDisplay'
patch = here / 'upstream-533.patch'
if sha256(patch.read_bytes()).hexdigest() != '0b5c75410b6027efcac71e0b8b872b48ba31e9310dad97da6d655a9ff21b7af4':
    raise SystemExit('PR #533 input changed')
for part in ('display', 'dp'):
    shutil.copytree(root / 'drivers/soc' / part, src / part)
subprocess.run(['git', 'apply', '--include=drivers/soc/*', patch], cwd=work, check=True)
shutil.copyfile(here/'DpExt.h', gop/'DpExt.h')
shutil.copyfile(here/'DisplayCopy.h', gop/'DisplayCopy.h')
shutil.copyfile(here/'Sm8750Dp.cpp', dp/'Sm8750Dp.cpp')
shutil.copyfile(here/'Y700Dp.h', dp/'Y700Dp.h')
shutil.copyfile(here/'SplitPlan.h', dp/'SplitPlan.h')
shutil.copyfile(here/'Y700PhyPower.h', dp/'Y700PhyPower.h')
spec = json.loads((root/'drivers/soc/dp/Sm8750Dp.json').read_text())
spec['personalities']['Sm8750Dp']['IOProviderClass'] = 'Sm8750Dwc3'
(dp/'Sm8750Dp.json').write_text(json.dumps(spec, indent=2)+'\n')
shutil.copyfile(root/"drivers/soc/dp/DpExternalModes.h", dp/"DpExternalModes.h")
# Keep the tested link training policy instead of the upstream PR’s dock-specific
# maximum pre-emphasis bit change. The rates already start at HBR3 in 917f843.
shutil.copyfile(root/"drivers/soc/dp/DpLinkTrain.h", dp/"DpLinkTrain.h")
subprocess.run([sys.executable, dp/'dp-phy-tables.py', 'header', dp, dp/'DpQmpTables.h'], check=True)

def once(s, old, new):
    if s.count(old) != 1:
        raise ValueError(old)
    return s.replace(old, new)

def span(s, a, b, new=''):
    start = s.index(a)
    return s[:start] + new + s[s.index(b, start):]

def edit(path, fn):
    path.write_text(fn(path.read_text()))

edit(gop/'GopRefresh.h', lambda s: once(s, 'fastHz < 30 || fastHz > 240 || slowHz < 30',
                                       'fastHz < 24 || fastHz > 240 || slowHz < 24'))

# Keep the host model in use. Never arm the EDID's first timing unconditionally:
# e.g. a 4K sink with VIC 16 must pick the actual backing store's raster.
def hotplug(s):
    s = once(s, '#include "DpExternalModes.h"', '#include "Y700Dp.h"')
    # Log the actual parse and training outcomes, without the monitor identity.
    s = once(s, '  DpHotplug() = default;', '''  DpHotplug() = default;
  struct Probe {
    unsigned blocks = 0, edid = 255, vic16 = 0, training = 255, attempts = 0;
    uint32_t active = 0;
  };
  erhaidpext::Timing requested{};
  uint32_t activations = 0;
  const Probe &probe() const { return probe_; }''')
    s = once(s, '  unsigned pinLanes_ = 0;', '  Probe probe_{};\n  unsigned pinLanes_ = 0;')
    s = once(s, '    pinLanes_ = 0;', '    probe_ = {};\n    pinLanes_ = 0;')
    s = once(s, '    if (parseEdid(bytes, length, edid) != EdidStatus::Ok) return DpHotplugStatus::BadEdid;',
             '''    probe_.blocks = unsigned(length / kEdidBlockBytes);
    const auto parsed = parseEdid(bytes, length, edid);
    probe_.edid = unsigned(parsed);
    if (parsed != EdidStatus::Ok) return DpHotplugStatus::BadEdid;
    probe_.vic16 = edid.hasVic(16);''')
    s = once(s, '    if (training.status != DpTrainStatus::Trained)',
             '''    probe_.training = unsigned(training.status);
    probe_.attempts = training.attempts;
    if (training.status != DpTrainStatus::Trained)''')
    s = once(s, '    const DpExternalModes modes = buildDpExternalModes',
             '    y700dp::filterModes(edid,training.link);\n    const DpExternalModes modes = buildDpExternalModes')
    return once(s, 'if (!io.startStream(training.link, modes.modes[0]))', '''const auto *selected = y700dp::select(modes, requested);
    if (!selected) return DpHotplugStatus::NoMode;
    probe_.active = modes.timingId(size_t(selected-modes.modes));
    if (!io.startStream(training.link, *selected))''').replace(
        '    modes_ = modes;', '    ++activations;\n    modes_ = modes;')
edit(dp/'DpHotplug.h', hotplug)
# EDID 1.3 does not require a preferred DTD if feature byte 24 bit 1 is clear.
# A direct monitor may then advertise 1080p only via its CTA video block.
def edid_parser(s):
    s = once(s, '    if (i && isDisplayDescriptor(descriptor)) continue;',
             '    if ((i || (bytes[19] == 3 && !(bytes[24] & 2))) && isDisplayDescriptor(descriptor)) continue;')
    # Some QHD monitors embed one product-type-zero DisplayID 1.2 section
    # with a Type I timing block. The EDID base already identifies the sink.
    s = once(s, '        if (!block[1] || !block[3]) return EdidStatus::BadExtension;',
             '''        const bool embeddedTimings = block[1] == 0x12 && block[4] == 0 &&
                                     block[2] >= 23 && block[5] == 0x03;
        if (!block[1] || (!block[3] && !embeddedTimings)) return EdidStatus::BadExtension;''')
    # This sink includes zero fill in the checksummed payload length. Only
    # stop at a sub-block boundary when the entire remaining tail is zero.
    return once(s, '    if (end - offset < 3) return EdidStatus::BadExtension;',
                '''    if (block[1] == 0x12 && offset > 5 && block[offset] == 0 &&
        allZero(block + offset, end - offset)) break;
    if (end - offset < 3) return EdidStatus::BadExtension;''')
edit(dp/'DpEdid.h', edid_parser)

def bridge_header(s):
    s = span(s, '    // Debug-only:', '    // Called from')
    s = span(s, '    // Debug: the raw EDID', '    void setOwner')
    s = span(s, '    // Training failure', '    uint32_t timingId()')
    s = span(s, '    uint32_t requestedTimingId()', 'private:', '''
    void bindEpoch(const uint32_t *epoch, uint32_t ticket) {
        fEpoch = epoch;
        fTicket = ticket;
    }
    bool sameConnection() const {
        return fEpoch && __atomic_load_n(fEpoch, __ATOMIC_ACQUIRE) == fTicket;
    }
    void choose(erhaidpext::Timing mode, bool restart) {
        if (restart) (void)fHotplug.hpd(fIo, false, false, 0);
        if (restart || !fLinkUp) fHotplug.requested = mode;
    }
    uint32_t activations() const { return fHotplug.activations; }
    sm8750dp::DpLink trainedLink() const { return fHotplug.link(); }
    bool catalog(erhaidpext::Catalog &out) const {
        return fLinkUp && y700dp::catalog(out, fHotplug.modes(), fTimingId);
    }
    bool retryable() const {
        using Status = sm8750dp::DpHotplugStatus;
        return fStatus != uint32_t(Status::InvalidPinLanes) &&
               fStatus != uint32_t(Status::UnsupportedTopology) &&
               fStatus != uint32_t(Status::NoMode);
    }
''')
    s = span(s, '    bool gdscOn(', '    bool powerUp(')
    s = span(s, '    bool probeOnly()', '    sm8750dp::DpAuxStatus auxTransfer')
    s = span(s, '    volatile uint32_t fForce', '    bool fPowered', '''
    uint32_t fSavedMode = 0, fSavedTypec = 0, fSavedOverride = 0, fSavedPower = 0;
    uint32_t fSavedAux = 0, fSavedComAux = 0, fSavedDispAux = 0, fSavedAuxCfg = 0;
    bool fGatesOwned = false, fColdCombo = false;
    const uint32_t *fEpoch = nullptr;
    uint32_t fTicket = 0;
''')
    s = span(s, '    uint32_t fRequestedTimingId', '    char fStage')
    s = span(s, '    bool fRetrainDirty', '    char fLastError')
    return s
edit(dp/'Sm8750DpBridge.h', bridge_header)

def bridge(s):
    s = span(s, 'extern "C" int erhai_usbss', 'using namespace', '#include "Y700PhyPower.h"\n')
    s = span(s, 'constexpr uint32_t kGdscCollapse', 'constexpr uint32_t kCbcEnable')
    s = span(s, 'bool DpBridge::gdscOn(', 'bool DpBridge::openWindows')
    s = span(s, 'void DpBridge::setForce(', 'bool DpBridge::linkUp()')
    s = span(s, 'const uint8_t *DpBridge::edidBytes', 'void DpBridge::setOwner(')
    s = span(s, 'uint32_t DpBridge::intrStatus1()', 'void DpBridge::formatStatus')
    # A GLINK detach or power-down can arrive halfway through a long
    # PLL/TPS poll. Cancel setup promptly, still drain idle on teardown.
    s = once(s, '        if ((rd(base, off) & mask) == value) return true;', '''
        if (delayUs >= 200 && !sameConnection()) return false;
        if ((rd(base, off) & mask) == value) return true;''')
    s = once(s, '        raw = rd(fDp, kAhbIntrStatus);', '''        if (!sameConnection()) return DpAuxStatus::IoError;
        raw = rd(fDp, kAhbIntrStatus);''')
    s = once(s, '    const uint32_t mdss = rd(fDispCc, kCcMdssGdsc);', '''
    if (!y700dp::clockAccessible(rd(fGcc, y700dp::kGccDisplayAhb))) {
        strlcpy(fLastError, "gcc-display-ahb-off", sizeof fLastError);
        return false;
    }
    const uint32_t mdss = rd(fDispCc, kCcMdssGdsc);''')
    s = once(s, '    if (!(mdss & (1u << 31)) || (ahb & kCbcOff)) {',
             '    if (!y700dp::displayAvailable(mdss, ahb, rd(fDispCc, y700dp::kDisplayMdp))) {')
    s = once(s, '    if (!qmpPowerUp()) return false;', '''    if (!qmpPowerUp()) {
        if (!fLastError[0]) strlcpy(fLastError, "aux-clock-start", sizeof fLastError);
        return false;
    }''')
    s = once(s, 'if (!fMapped || !fDp || !fQmp || !buf', 'if (!y700_dp_current() || !fMapped || !fDp || !fQmp || !buf')
    s = once(s, '    if (offset > 0xffu || !buf || !size) return DpAuxStatus::IoError;', '''    if (offset >= kEdidMaxBytes || !buf || !size || size > kEdidMaxBytes-offset)
        return DpAuxStatus::IoError;
    if (offset >= 256) {
        uint8_t segment = uint8_t(offset >> 8);
        const auto status = bridge->auxTransfer(false, false, true, 0x30, &segment, 1, 4);
        if (status != DpAuxStatus::Ack) return status;
    }''')
    s = span(s, '    // TCSR USB3 clock reference', '    // AUX\'s RCG', '''    // TCSR map starts at the page boundary. The USB3 reference is at +8.
    static_assert(kHwGccUsb3PhyGdsc == sm8750hw::kGccUsb3PhyGdsc &&
                  kHwTcsrUsb3ClkRef == sm8750hw::kTcsrUsb3ClkRef);
    struct Power {
        volatile uint8_t *gccBase, *ref;
        uint32_t gcc(uint32_t offset) { return mmioRd32(gccBase, offset); }
        void gccWrite(uint32_t offset, uint32_t v) { mmioWr32(gccBase, offset, v); }
        void udelay(uint32_t us) { IODelay(us); }
        uint32_t tcsrUsb3() { return mmioRd32(ref, kHwTcsrUsb3ClkRef & 0xfffu); }
        void tcsrUsb3Write(uint32_t v) { mmioWr32(ref, kHwTcsrUsb3ClkRef & 0xfffu, v); }
    } power{fGcc, fTcsr};
    if (!y700_dp_current() || !y700dp::phyPower(power)) {
        strlcpy(fLastError, "shared-phy-off", sizeof fLastError);
        return false;
    }
    fSavedAux = rd(fGcc, kHwGccUsb3PhyAux);
    fSavedComAux = rd(fGcc, kHwGccUsb3PhyComAux);
    fSavedDispAux = rd(fDispCc, kCcDpAux);
    fSavedAuxCfg = rd(fDispCc, kCcDpAuxRcg + kRcgCfg);
    if ((rd(fDispCc, kCcDpLink) | rd(fDispCc, kCcDpLinkIntf) |
         rd(fDispCc, kCcDpPixel0)) & kCbcEnable) {
        strlcpy(fLastError, "dp-clocks-busy", sizeof fLastError);
        return false;
    }
    fGatesOwned = true;
    if (!branchOn(fGcc, kHwGccUsb3PhyAux) || !branchOn(fGcc, kHwGccUsb3PhyComAux)) return false;
''')
    s = once(s, '(void)waitBits(fDispCc, kCcDpAuxRcg, 1u, 0u, 200, 10);',
             'if (!waitBits(fDispCc, kCcDpAuxRcg, 1u, 0u, 200, 10)) return false;')
    s = once(s, '    wr(fQmp, kHwComPowerDown, kHwComPowerOn);', '''    if (!y700_dp_current()) return false;
    fSavedMode = rd(fQmp, kHwComPhyMode);
    fSavedTypec = rd(fQmp, kHwComTypec);
    fSavedOverride = rd(fQmp, kHwComResetOvrd);
    fSavedPower = rd(fQmp, kHwComPowerDown);
    const uint32_t reset = rd(fQmp, kHwComSwReset), swi = rd(fQmp, kHwComSwi);
    if ((reset & 1u) && plan.lanes == 4 && !plan.usb3 && plan.qmpMode == kHwQmpModeDp) {
        // SM8750 QMP v8: the USB PCS sits at +0x1e00 in this same window.
        // Read only once AUX and COM_AUX have been clocked by qmpPowerUp.
        const y700dp::ComboState seen{fSavedMode,reset,swi,fSavedOverride,
            rd(fGcc,kHwGccUsb3PhyPipe),rd(fQmp,0x1e00),rd(fQmp,0x1e14),
            rd(fQmp,0x1e44),y700_dp_usb_config()};
        const bool idle = seen.allowCold(plan.lanes,plan.usb3) &&
            y700dp::qmpByte(fSavedTypec) && y700dp::qmpByte(fSavedPower);
        IOLog("Y700 DP: cold-com idle=%u pipe=%#x pcs=%#x/%#x/%#x usb=%#x\\n",
              unsigned(idle),seen.pipe,seen.pcsReset,seen.pcsStatus,seen.pcsStart,seen.usb);
        if (idle && rd(fQmp,kHwComTypec)==fSavedTypec && rd(fQmp,kHwComPowerDown)==fSavedPower &&
            rd(fQmp,kHwComSwReset)==reset && rd(fQmp,kHwComPhyMode)==fSavedMode &&
            rd(fQmp,kHwComResetOvrd)==fSavedOverride && rd(fQmp,kHwComSwi)==swi &&
            rd(fQmp,0x1e00)==seen.pcsReset && rd(fQmp,0x1e14)==seen.pcsStatus &&
            rd(fQmp,0x1e44)==seen.pcsStart && rd(fGcc,kHwGccUsb3PhyPipe)==seen.pipe &&
            y700_dp_usb_config()==seen.usb && y700_dp_current() && sameConnection()) {
            fColdCombo = true;
            const bool ok = y700dp::startCold(
                [this](uint32_t r,uint32_t v){ wr(fQmp,r,v); },
                [this](uint32_t r){ return rd(fQmp,r); },typec);
            if (!ok || !y700_dp_current()) {
                strlcpy(fLastError, "cold-com-readback", sizeof fLastError);
                return false;
            }
            fQmpComConfigured = true;
            return true;
        }
    }
    if ((fSavedMode & kHwQmpModeDp) || reset ||
        (plan.lanes == 4 && (swi || fSavedOverride))) {
        strlcpy(fLastError, "combo-phy-busy", sizeof fLastError);
        note("DP COM busy mode=%#x reset=%#x swi=%#x override=%#x", fSavedMode,
             reset, swi, fSavedOverride);
        return false;
    }
    wr(fQmp, kHwComPowerDown, kHwComPowerOn);''')
    s = span(s, '    int rc = -1;', '    fQmpComConfigured = true;')
    s = s.replace('    fProbed = false;\n', '')
    s = once(s, '    DpQmpPhySettings settings;', '    if (!y700_dp_current()) return false;\n    DpQmpPhySettings settings;')
    s = once(s, '        if (fQmpPowered) {', '        if (fQmpComConfigured && fQmpPowered) {')
    s = once(s, '        if (fQmpComConfigured && fQmp) {', '''        if (fColdCombo && fQmp) {
            y700dp::restoreCold([this](uint32_t r,uint32_t v){ wr(fQmp,r,v); },
                                fSavedTypec, fSavedPower);
            fColdCombo = false;
        } else if (fQmpComConfigured && fQmp) {''')
    s = span(s, '            wr(fQmp, kHwComTypec, kHwTypecPortSelectMux);', '        if (fLinkClocksOn)', '''            wr(fQmp, kHwComTypec, fSavedTypec);
            wr(fQmp, kHwComPhyMode, fSavedMode);
            wr(fQmp, kHwComResetOvrd, fSavedOverride);
            wr(fQmp, kHwComPowerDown, fSavedPower);
        }
        if (fGatesOwned) {
            auto gate = [this](volatile uint8_t *base, uint32_t off, uint32_t orig) {
                if (!(orig & kCbcEnable)) wr(base, off, rd(base, off) & ~kCbcEnable);
            };
            gate(fDispCc, kCcDpPixel0, 0);
            gate(fDispCc, kCcDpLinkIntf, 0);
            gate(fDispCc, kCcDpLink, 0);
            gate(fDispCc, kCcDpAux, fSavedDispAux);
            wr(fDispCc, kCcDpAuxRcg + kRcgCfg, fSavedAuxCfg);
            wr(fDispCc, kCcDpAuxRcg, rd(fDispCc, kCcDpAuxRcg) | kHwRcgUpdate);
            (void)waitBits(fDispCc, kCcDpAuxRcg, 1u, 0u, 200, 10);
            gate(fGcc, kHwGccUsb3PhyComAux, fSavedComAux);
            gate(fGcc, kHwGccUsb3PhyAux, fSavedAux);
            fGatesOwned = false;
        }
''')
    s = span(s, '    fRetrainDirty = false;', '    fActiveMode = 0;')
    s = span(s, '    if (fSkipTpg)', '    live("stream-start");',
             '    if (sm8750dpout::active() || !y700_dp_current() || !y700dp::supports(timing)) return false;\n')
    s = once(s, '    const Mnd mnd = solvePixelMnd(timed.pixelKhz, fQmpVcoDivKhz);', '''
    if (!fQmpVcoDivKhz || timed.pixelKhz >= fQmpVcoDivKhz) return false;
    const Mnd mnd = solvePixelMnd(timed.pixelKhz, fQmpVcoDivKhz);''')
    s = once(s, '    return readyLink || readyVideo;',
             '    return y700dp::baseline(timing) ? (readyLink || readyVideo) : (readyLink && readyVideo);')
    s = once(s, 'if (!sm8750dpout::start(timing))', 'if (!y700_dp_current() || !sm8750dpout::start(timing))')
    s = s.replace('!y700_dp_current()', '!sameConnection() || !y700_dp_current()')
    s = s[:s.index('// The EDID mode behind a timing element ID:')]
    s = wide_stream(s)
    return s + '''
// Called only under the lease held by the worker. Disconnect also rolls back
// partial power-up, including the case where the first AUX transaction failed.
void DpBridge::reconcile(const PortState &port, bool havePort, bool irq)
{
    if (!havePort || !sameConnection() || !y700dp::route(port) || !y700_dp_current()) {
        (void)fHotplug.hpd(fIo, false, false, 0);
        powerDown();
        sm8750dpout::resetFront();
        return;
    }
    const auto plan = plugPlan(port);
    if (!fPowered) {
        if (!powerUp(port, plan)) return;
        const uint8_t d0 = 1;
        // A direct USB-C sink may still be waking when HPD first rises.
        if (fIo.auxWrite(0x00600, &d0, 1) == DpAuxStatus::Ack) IOSleep(2);
    }
    const auto status = fHotplug.hpd(fIo, true, irq, plan.lanes);
    const auto &probe = fHotplug.probe();
    IOLog("Y700 DP: blocks=%u edid=%u vic16=%u train=%u attempts=%u\\n",
          probe.blocks, probe.edid, probe.vic16, probe.training, probe.attempts);
    fStatus = uint32_t(status);
    if (status == DpHotplugStatus::Active && fStreamOn && sameConnection() && y700_dp_current()) {
        fTimingId = probe.active;
        fActiveMode = 3;
        fLinkUp = true;
    } else {
        if (!fLastError[0]) {
            const char *reason = "aborted";
            switch (status) {
                case DpHotplugStatus::NoSink: reason = "waiting-for-sink"; break;
                case DpHotplugStatus::UnsupportedTopology: reason = "multiple-sinks"; break;
                case DpHotplugStatus::EdidAuxError: reason = "edid-aux"; break;
                case DpHotplugStatus::BadEdid: reason = "edid-parse"; break;
                case DpHotplugStatus::TrainFailed: reason = "dpcd-or-training"; break;
                case DpHotplugStatus::NoMode: reason = "no-matching-timing"; break;
                case DpHotplugStatus::StreamFailed: reason = "stream-failed"; break;
                default: break;
            }
            strlcpy(fLastError, reason, sizeof fLastError);
        }
        fLinkUp = false;
        fActiveMode = 0;
        fTimingId = 0;
    }
}
} // namespace sm8750dpbridge
'''
edit(dp/'Sm8750DpBridge.cpp', bridge)

def out(s):
    s = span(s, '//   framebuffer ', '#include "Sm8750DpOut.h"', '#include "Y700Dp.h"\n')
    s = span(s, '// fix6: the front buffer', 'constexpr uint32_t kSize', '''constexpr uint64_t kFbBase = erhaidpext::kFramebufferPhys;
constexpr uint32_t kFbStride = erhaidpext::kRowBytes;
constexpr uint32_t kActiveW = erhaidpext::kWidth, kActiveH = erhaidpext::kHeight;
''')
    s = span(s, '// The raster is fixed', 'struct IntfTiming')
    s = once(s, '    gTouched = true;', '''    // CTL0 uses VIG0/1 and LM0/1 on the Y700. No other CTL may own
    // INTF0, LM4 or DMA0 when we start. DpuHw.h defines six CTLs.
    for (unsigned i = 0; i != 6; ++i) {
        if (i == kCtlIdx) continue;
        const uint32_t b = kCtlBase + i * kCtlStride;
        if ((mmioRd(b + kCtlLayerActive) & kLm4ActiveBit) ||
            (mmioRd(b + kCtlIntfActive) & kIntf0ActiveBit) ||
            ((mmioRd(b + kCtlPipeActive) | mmioRd(b + kCtlFetchActive)) & kDma0ActiveBit))
            return false;
    }
    if (!y700_dp_current()) return false;
    gTouched = true;''')
    s = once(s, '(fbPhys & 3u) == 0u', 'erhaidpext::frame(fbPhys) && y700_dp_current()')
    s = s.replace('not a 2560x1440 DTD', 'not a 1920x1080 timing')
    return dynamic_output(s)
edit(dp/'Sm8750DpOut.cpp', out)

# An independent subclass leaves the original panel's Y700 refresh hooks,
# probe order, touch association and copy/flip policy intact.
def external(s):
    s = s[:s.index('// UniXNU-piano (2026-11-11): the display\'s nub')]
    s = span(s, '// sm8750-dp-ext=1: the second, fixed', 'IOService *NativeGopDisplay::probe')
    s = span(s, '    // The second personality (NativeGopDisplayRole', '    IORegistryEntry *node = adtNode', '''    OSString *role = OSDynamicCast(OSString, getProperty("NativeGopDisplayRole"));
    if (!role || !role->isEqualTo(erhaidpext::kRole)) return nullptr;
    fExternal = true;
''')
    s = span(s, '// sm8750-dp-ext=1: the external instance\'s fixed', 'bool NativeGopDisplay::setupExternalFramebuffer')
    s = once(s, '    fVideo.v_baseAddr = erhaidpext::kFramebufferPhys;', '''    uint64_t base = 0, size = 0;
    auto *node = adtNode(getProvider());
    if (!adtNumber(node, "framebuffer-base", &base) || !adtNumber(node, "framebuffer-size", &size) ||
        !readFramebuffer() || fVideoPhys != base ||
        !erhaidpext::validLayout(base, size, fVideo.v_width, fVideo.v_height, fVideo.v_rowBytes, fVideo.v_depth)) {
        GOPLOG("unexpected boot framebuffer layout, refusing external display\\n");
        return false;
    }
    memset(&fVideo, 0, sizeof(fVideo));
    fVideo.v_baseAddr = erhaidpext::kFramebufferPhys;''')
    s = span(s, '    if (fExtDoubleBuffer && !mapBuffer', '    setProperty("ext-double-buffer",', '''    if (!fExtDoubleBuffer || !mapBuffer(erhaidpext::kFramebufferBPhys, &fExtBackMap, &fExtBufs[1])) {
        OSSafeReleaseNULL(fScanoutMap);
        OSSafeReleaseNULL(fExtBackMap);
        return false;
    }
    memset(fExtBufs[0], 0, bytes);
    memset(fExtBufs[1], 0, bytes);
    __asm__ volatile("dsb sy" ::: "memory");
''')
    s = once(s, '    if (!IOMobileFramebufferLegacy::start(provider)) {', '''    provider->setProperty("DisplayPortCount", 2ULL, 32);
    if (!IOMobileFramebufferLegacy::start(provider)) {''')
    s = once(s, '        // copyProperty (+1)', '''        dp->callPlatformFunction("Y700DpFramebuffer", false, this, nullptr, nullptr, nullptr);
        // copyProperty (+1)''')
    s = once(s, '    GOPLOG("stop\\n");', '''    GOPLOG("stop\\n");
    provider->setProperty("DisplayPortCount", 1ULL, 32);
    if (auto *m = IOService::serviceMatching("Sm8750Dp")) {
        if (auto *dp = IOService::copyMatchingService(m)) {
            dp->callPlatformFunction("Y700DpFramebuffer", false, nullptr, nullptr, nullptr, nullptr);
            dp->release();
        }
        m->release();
    }''')
    s = span(s, '        uint32_t bootConnected = 0;', '        fPlugTimer = IOTimerEventSource::timerEventSource')
    s = span(s, '            // No poll timer:', '        fPlugged = false;', '''            GOPLOG("no DP link-state timer\\n");
            return false;
        }
''')
    s = s.replace('erhai-dp-ext', 'y700-dp-ext')
    s = s.replace('external display (sm8750-dp-ext=1)', 'Y700 external display')
    s = once(s, '        fPlugTimer->setTimeoutMS(500);', '''        // Notify the DP worker as soon as the external buffers are ready.
        fPlugTimer->setTimeoutMS(1);''')
    s = s.replace('external: timings 2560x1440 at 120/100/60 Hz', 'external: CTA VIC 16')
    # Keep the frame below the kernel stack probe threshold. Each worker
    # stops accessing its descriptor before decrementing pending.
    s = once(s, '    BandWork works[16] = {};', '''    auto *works = static_cast<BandWork *>(IOMalloc(16 * sizeof(BandWork)));
    if (!works) return true;
    bzero(works, 16 * sizeof(BandWork));''')
    s = once(s, '        aborted |= result.aborted;\n    }',
             '        aborted |= result.aborted;\n    }\n    IOFree(works, 16 * sizeof(BandWork));')
    s=dynamic_external(s)
    s=once(s,'#include "DpExt.h"', '#include "DisplayCopy.h"')
    s=once(s,'    fThumbPeriod = 30;', '    fThumbPeriod = 0;')
    s=once(s,'    const bool sample = full && (!refresh || thumb);',
           '    const bool sample = y700copy::sampleFrame(full, refresh, thumb, fCopies);')
    s=once(s,'    if (refresh)\n        return false;\n    const uint64_t samples',
           '    if (refresh || !sample)\n        return false;\n    const uint64_t samples')
    s=once(s,'        uint32_t count = 0;\n        if (scaled)', '''        if (haveBase && y700copy::linearRow(base, scaled, uint32_t(fVideo.v_width), uint32_t(fVideo.v_height),
                scanout, fVideo.v_rowBytes, r, y, haveCursor, onPanel)) {
            const uint64_t now = mach_absolute_time();
            uint64_t elapsed = 0;
            absolutetime_to_nanoseconds(now - mark, &elapsed);
            result->writeNs += elapsed;
            mark = now;
            continue;
        }
        uint32_t count = 0;
        if (scaled)''')
    return s
edit(gop/'NativeGopDisplay.cpp', external)
spec = json.loads((src/'display/gop/NativeGopDisplay.json').read_text())
name = 'Y700ExternalDisplay'
bundle = 'org.erhai.driver.' + name
personality = spec['personalities']['NativeGopDisplayExternal']
personality.update(CFBundleIdentifier=bundle, IOClass=name, NativeGopDisplayRole='y700-dp-ext')
spec.update(name=name, bundle=bundle, personalities={name: personality})
spec['vtable']['class'] = name
spec['objects'] = f'/build/native-kexts/{name}/objects.json'
(work/(name+'.json')).write_text(json.dumps(spec, indent=2)+'\n')

# PR #533 adds EDID 1.3 support for HDMI bridges. 1.2 remains unsupported.
# test.cpp checks both 1.3 and 1.4, and uses this 1.2 case as the lower bound.
edit(dp/'tests/dp_d0_host.cpp', lambda s: once(s, 'mutate(19, 3, Edid::UnsupportedVersion);',
                                               'mutate(19, 2, Edid::UnsupportedVersion);'))
