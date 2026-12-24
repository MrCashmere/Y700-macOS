// SPDX-License-Identifier: BSD-2-Clause-Patent
// Use the real DpHotplug and DP training code with the repository AUX sink.
#define main original_dp_tests
#include "tests/dp_d0_host.cpp"
#undef main
#include "Sink.h"
#include <cassert>
extern unsigned auxMode[2];
#include "Y700PhyPower.h"
#include "Model.h"

using sm8750dpbridge::DpBridge;
struct Screen::Engine {
    DpBridge dp;
    HotplugSink sink;
    bool mixed=false, scanning=false;
    uint8_t gcc=0,tcsr=0;
    uint32_t disp[kHwDispCcBytes/4]{},controller[0x3000/4]{},tx[0x1000/4]{};
    explicit Engine(unsigned lanes):sink({}) {
        sink.caps[1]=0x1e;
        for (unsigned i=0;i<16;i++) sink.script.push_back({{kDpHbr3Khz,lanes}});
        disp[kCcMdssGdsc/4]=1u<<31;
        dp.fGcc=&gcc; dp.fTcsr=&tcsr;
        dp.fDispCc=reinterpret_cast<uint8_t *>(disp);
        dp.fQmp=reinterpret_cast<uint8_t *>(tx);
        dp.fDp=reinterpret_cast<uint8_t *>(controller);
    }
};
// The USB and DP clients use the same COM, GCC and link backing storage.
// Any shared register write by the DP driver in D/F fails immediately.
static Screen *screen;
static uint32_t &reg(volatile uint8_t *base,unsigned off,bool write) {
    auto &s=*screen;
    auto &e=*s.engine;
    auto &d=e.dp;
    assert(!(off&3));
    if (base==d.fTcsr) {
        assert(!write && off==(kHwTcsrUsb3ClkRef&0xfff));
        return *s.ref;
    }
    if (base==d.fGcc) {
        static uint32_t domain=0xfa222800, display=1, complete=sm8750hw::kGdscPowerUpComplete;
        if (write) assert(!e.mixed && (off==kHwGccUsb3PhyAux || off==kHwGccUsb3PhyComAux));
        switch(off) {
            case kHwGccUsb3PhyAux: return *s.aux;
            case kHwGccUsb3PhyComAux: return *s.comAux;
            case kHwGccUsb3PhyPipe: return *s.pipe;
            case kHwGccUsb3PhyGdsc: return domain;
            case kHwGccUsb3PhyGdsc+sm8750hw::kGdscCfgOff: return complete;
            case y700dp::kGccDisplayAhb: return display;
            default: assert(false);
        }
    }
    if (base==d.fDispCc) {
        assert(off<sizeof(e.disp));
        return e.disp[off/4];
    }
    assert((*s.ref&1) && (*s.aux&1) && (*s.comAux&1));
    if (base==d.fQmp) {
        assert(off<kHwQmpBytes);
        if (off<kQmpDpSerdes) {
            assert(!write || (!e.mixed && off<=0x1c));
            return s.com[off/4];
        }
        return e.tx[(off-kQmpDpSerdes)/4];
    }
    assert(base==d.fDp && off<sizeof(e.controller));
    if (off>=kHwDpLink && off<kHwDpLink+sizeof(s.link)) {
        assert(d.fLinkClocksOn);
        return s.link[(off-kHwDpLink)/4];
    }
    return e.controller[off/4];
}
static uint32_t mmioRd32(volatile uint8_t *base,unsigned off) {
    auto &d=screen->engine->dp;
    uint32_t raw=reg(base,off,false);
    if (base==d.fQmp) {
        if (off<kQmpDpSerdes) return raw*0x01010101u;
        if (off==kQmpDpSerdes+kSerdesCReadyStatus) return kCReady;
        if (off==kQmpDpSerdes+kSerdesCmnStatus) return kCmnFreqDone|kCmnPllLocked;
        if (off==kQmpDpPhy+kDpPhyStatus) return kPhyReady|kPhyTsyncDone;
    }
    return raw;
}
static void mmioWr32(volatile uint8_t *base,unsigned off,unsigned value) {
    auto &d=screen->engine->dp;
    auto &r=reg(base,off,true);
    if (base==d.fGcc) value=(value&~(1u<<31))|((value&1)?0:1u<<31);
    if (base==d.fDispCc && (off==kCcDpAuxRcg || off==kCcDpLinkRcg || off==kCcDpPixel0Rcg))
        value&=~kHwRcgUpdate;
    if (base==d.fDp && off==kHwDpLink+kLinkStateCtrl)
        screen->link[kLinkMainlinkReady/4]=value==0x80;
    r=value;
}
extern "C" uint32_t y700_dp_usb_config() {assert(!screen->engine->mixed);return 13;}
static void IODelay(unsigned) {}
static void IOSleep(unsigned) {}
static void IOLog(const char *,...) {}
namespace sm8750dpout {
bool active() {return screen->engine->scanning;}
void stop() {screen->engine->scanning=false;}
void resetFront() {assert(!active());}
bool start(const DpExternalTiming &mode) {
    assert(!active() && mode.pixelHz);
    return screen->engine->scanning=!screen->fail &&
        !(screen->rejectQhd && mode.horizontal.active==2560);
}
}
#include "Model.inc"
namespace sm8750dpbridge {
bool DpBridge::init() {fOpened=fMapped=true; return true;}
void DpBridge::note(const char *,...) {}
void DpBridge::live(const char *) {}
bool DpBridge::waitIntr2Ack(uint32_t,uint32_t) {return true;}
void DpBridge::ackPendingIntr1() {}
void DpBridge::ackPendingIntr2() {}
Aux DpBridge::Io::auxRead(uint32_t a,uint8_t *p,size_t n) {return screen->engine->sink.auxRead(a,p,n);}
Aux DpBridge::Io::auxWrite(uint32_t a,const uint8_t *p,size_t n) {
    if (a==0x600) return Aux::Ack;
    return screen->engine->sink.auxWrite(a,p,n);
}
Aux DpBridge::Io::readEdid(size_t off,uint8_t *p,size_t n) {return screen->engine->sink.readEdid(off,p,n);}
void DpBridge::Io::setPattern(Pattern p) {screen->engine->sink.setPattern(p);}
void DpBridge::Io::delayUs(unsigned us) {screen->engine->sink.delayUs(us);}
bool DpBridge::Io::setPhy(uint32_t rate,unsigned lanes,unsigned swing,unsigned pre) {
    return screen->engine->sink.setPhy(rate,lanes,swing,pre) && bridge->configurePhy(rate,lanes,swing,pre);
}
bool DpBridge::Io::startStream(DpLink link,const DpExternalTiming &mode) {
    assert(bridge->enableMode()==3);
    return screen->engine->sink.startStream(link,mode) && bridge->startTpgStream(link,mode);
}
void DpBridge::Io::teardown() {
    screen->engine->sink.teardown();
    bridge->stopStream();
}
} // namespace sm8750dpbridge

Screen::Screen(unsigned n):engine(new Engine(n)) {}
Screen::~Screen() {
    assert(!auxMode[0] && !auxMode[1] && !failures && !engine->scanning);
    if (screen==this) screen=nullptr;
    delete engine;
}
void Screen::choose(erhaidpext::Timing t,bool restart) {engine->dp.choose(t,restart);}
void Screen::setEnableMode(unsigned m) {engine->dp.setEnableMode(m);}
unsigned Screen::activeMode() const {return engine->dp.activeMode();}
const uint8_t *Screen::audioEdid(size_t &n) const {return engine->dp.audioEdid(n);}
bool Screen::linkUp() const {return engine->dp.linkUp();}
bool Screen::catalog(erhaidpext::Catalog &out) const {return engine->dp.catalog(out);}
bool Screen::healthyIrq() {
    assert(y700_dp_current() && linkUp() && *epoch==issued);
    engine->sink.irqStatus=badIrq ? StatusBytes{} : kEqOk;
    return engine->dp.healthyIrq();
}
DpLink Screen::trainedLink() const {return engine->dp.trainedLink();}
void Screen::reconcile(const PortState &p,bool up,bool irq) {
    screen=this;
    auto &d=engine->dp;
    assert(auxMode[0]==unsigned(p.orientation)+2);
    if (!up) {
        assert(!(link[0x200/4]&1) && !(link[0x228/4]&0x100066));
        d.reconcile(p,false,false);
        assert(!linkUp() && !engine->sink.streamOn && !engine->scanning && !d.fQmpPowered);
        ++stops;
        return;
    }
    assert(y700_dp_current() && epoch && *epoch==issued && y700dp::route(p));
    engine->mixed=plugPlan(p).usb3;
    d.bindShared(permit);
    d.bindEpoch(epoch,issued);
    Block cta{2,3,8,0,0x23,9,4,1};
    if (!audio) cta[5]=0x11;
    seal(cta.data());
    auto base=baseBlock(k1080p60,1);
    putDtd(base,72,k1440p120);
    seal(base.data());
    engine->sink.edid=wireEdid({base,cta});
    d.reconcile(p,true,irq);
    if (!d.linkUp()) return;
    assert(engine->scanning && d.fStreamOn && d.activeMode()==3);
    assert(d.fBorrowed==engine->mixed);
    ++starts;
}
void checkBudget() {
    constexpr DpTiming q120{486330,2560,160,32,64,1440,50,3,5,true,false};
    constexpr DpTiming q240{972680,2560,160,48,32,1440,50,3,5,true,false};
    for (auto lanes:{2u,4u}) {
        EdidInfo edid{};
        DpLink trained{kDpHbr3Khz,lanes};
        for (auto &t:{k1080p60,q120,q240,k4k60Cta})
            edid.modes[edid.modeCount++]={t,0,true};
        y700dp::filterModes(edid,trained);
        const auto menu=buildDpExternalModes(edid,trained,DpPixelFormat::Rgb8);
        bool fast=false,uhd=false,normal=false;
        for (unsigned i=0;i<menu.count;i++) {
            const auto hz=menu.modes[i].pixelHz;
            fast|=hz==972680000; uhd|=hz==594000000; normal|=hz==486330000;
        }
        assert(normal && fast==(lanes==4) && uhd==(lanes==4));
    }
}
