#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Derive a TB322FC-only source tree in a fresh directory. Leave 917f843 intact."""
from pathlib import Path
from hashlib import sha256
import json
import shutil
import subprocess
import sys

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
shutil.copyfile(here/'Sm8750Dp.cpp', dp/'Sm8750Dp.cpp')
shutil.copyfile(here/'Y700Dp.h', dp/'Y700Dp.h')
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

# Keep the host model in use. Never arm the EDID's first timing unconditionally:
# e.g. a 4K sink with VIC 16 must pick the actual backing store's raster.
def hotplug(s):
    s = once(s, '#include "DpExternalModes.h"', '#include "Y700Dp.h"')
    return once(s, 'if (!io.startStream(training.link, modes.modes[0]))', '''const auto *selected = y700dp::select(modes);
    if (!selected) return DpHotplugStatus::NoMode;
    if (!io.startStream(training.link, *selected))''')
edit(dp/'DpHotplug.h', hotplug)

def bridge_header(s):
    s = span(s, '    // Debug-only:', '    // Called from')
    s = span(s, '    // Debug: the raw EDID', '    void setOwner')
    s = span(s, '    // Training failure', '    uint32_t timingId()')
    s = span(s, '    uint32_t requestedTimingId()', 'private:')
    s = span(s, '    bool gdscOn(', '    bool powerUp(')
    s = span(s, '    bool probeOnly()', '    sm8750dp::DpAuxStatus auxTransfer')
    s = span(s, '    volatile uint32_t fForce', '    bool fPowered', '''
    uint32_t fSavedMode = 0, fSavedTypec = 0, fSavedOverride = 0, fSavedPower = 0;
    uint32_t fSavedAux = 0, fSavedComAux = 0, fSavedDispAux = 0, fSavedAuxCfg = 0;
    bool fGatesOwned = false;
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
         rd(fDispCc, kCcDpPixel0)) & kCbcEnable) return false;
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
    if ((fSavedMode & kHwQmpModeDp) || (rd(fQmp, kHwComSwReset) & 1u) ||
        (plan.lanes == 4 && rd(fQmp, kHwComSwi))) return false;
    wr(fQmp, kHwComPowerDown, kHwComPowerOn);''')
    s = span(s, '    int rc = -1;', '    fQmpComConfigured = true;')
    s = s.replace('    fProbed = false;\n', '')
    s = once(s, '    DpQmpPhySettings settings;', '    if (!y700_dp_current()) return false;\n    DpQmpPhySettings settings;')
    s = once(s, '        if (fQmpPowered) {', '        if (fQmpComConfigured && fQmpPowered) {')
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
             '    if (!y700_dp_current() || !y700dp::supports(timing)) return false;\n')
    s = once(s, 'if (!sm8750dpout::start(timing))', 'if (!y700_dp_current() || !sm8750dpout::start(timing))')
    s = s[:s.index('// The EDID mode behind a timing element ID:')]
    return s + '''
// Called only under the lease held by the worker. Disconnect also rolls back
// partial power-up, including the case where the first AUX transaction failed.
void DpBridge::reconcile(const PortState &port, bool havePort, bool irq)
{
    if (!havePort || !y700dp::route(port) || !y700_dp_current()) {
        (void)fHotplug.hpd(fIo, false, false, 0);
        powerDown();
        sm8750dpout::resetFront();
        return;
    }
    const auto plan = plugPlan(port);
    if (!fPowered) {
        if (!powerUp(port, plan)) return;
        const uint8_t d0 = 1;
        (void)fIo.auxWrite(0x00600, &d0, 1);
    }
    const auto status = fHotplug.hpd(fIo, true, irq, plan.lanes);
    fStatus = uint32_t(status);
    if (status == DpHotplugStatus::Active && fStreamOn && y700_dp_current()) {
        fTimingId = erhaidpext::kDefaultTimingId;
        fActiveMode = 3;
        fLinkUp = true;
    } else {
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
    return s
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
        getPlatform()->getConsoleInfo(&fVideo) != kIOReturnSuccess ||
        (fVideo.v_baseAddr & ~3ULL) != base ||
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
    s = s.replace('external: timings 2560x1440 at 120/100/60 Hz', 'external: CTA VIC 16')
    # Keep the frame below the kernel stack probe threshold. Each worker
    # stops accessing its descriptor before decrementing pending.
    s = once(s, '    BandWork works[16] = {};', '''    auto *works = static_cast<BandWork *>(IOMalloc(16 * sizeof(BandWork)));
    if (!works) return true;
    bzero(works, 16 * sizeof(BandWork));''')
    s = once(s, '        aborted |= result.aborted;\n    }',
             '        aborted |= result.aborted;\n    }\n    IOFree(works, 16 * sizeof(BandWork));')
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
