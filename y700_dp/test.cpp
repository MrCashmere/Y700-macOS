// SPDX-License-Identifier: BSD-2-Clause-Patent
// Use upstream's synthetic AUX sink and EDID wire fixtures. Exercise the
// Y700 policy separately from the generic model's different mode assumptions.
#define main genericDpTests
#include "tests/dp_d0_host.cpp"
#undef main
#include <Y700Dp.h>
#include <Y700PhyPower.h>
#include "ModeBudgetTest.h"
#include "SplitPlanTest.h"
#include "ModeMenuTest.h"
#include "UltraModeTest.h"

static Sm8750PortEvent snapshot{};
extern "C" int y700_dp_snapshot(Sm8750PortEvent *out) {
    if (!out || !snapshot.length) return 0;
    *out = snapshot;
    return 1;
}
static unsigned takes, drops, dir, lanes;
static bool allow, current;
extern "C" int y700_dp_acquire(unsigned d, unsigned n) {
    ++takes;
    dir = d;
    lanes = n;
    return current = allow;
}
extern "C" int y700_dp_current() { return current; }
extern "C" void y700_dp_release() { ++drops; current = false; }

static void registration() {
    unsigned joins = 0, slept = 0;
    auto delay = [&](unsigned ms) { slept += ms; };
    CHECK(y700dp::joinParent([&] { return ++joins == 3; }, delay));
    CHECK(slept == 40 && joins == 3);
    joins = slept = 0;
    CHECK(!y700dp::joinParent([&] { ++joins; return false; }, delay));
    CHECK(joins == 10 && slept == 180);

    Sm8750PortEvent raw{};
    y700dp::Reports e{};
    CHECK(y700_dp_snapshot(&raw) == 0 && !e.accept(&raw));
    snapshot = {0xfffffffeu, kNotifyBytes,
                {12,128,0,0,2,0,0,0,0x16,0,1,0xff,0,1,2,0,0,0,1,0xff,0x43}};
    CHECK(y700_dp_snapshot(&raw) == 1 && e.accept(&raw));
    CHECK(y700dp::route(e.port) && e.port.hpd && e.port.orientation == 1);
    CHECK(!e.accept(&raw) && e.port.events == 1);
    raw.sequence++;
    raw.data[12] = 1;
    raw.data[14] = raw.data[20] = 0;
    CHECK(!e.accept(&raw) && e.port.hpd);
    raw.data[12] = 0;
    CHECK(e.accept(&raw) && !e.port.hpd && e.reset);
    // A live unplug won the registration race. Do not replay an old attach.
    CHECK(y700_dp_snapshot(&raw) == 1 && !e.accept(&raw) && !e.port.attached);
    raw.sequence = 0;
    CHECK(e.accept(&raw) && y700dp::route(e.port) && e.reset);
    e.reset = false;
    raw.sequence = 1;
    raw.data[20] |= 0x80;
    CHECK(e.accept(&raw) && e.irq && !e.reset);
    raw.sequence = 2;
    raw.data[13] = 0;
    raw.data[20] = 0x43;
    CHECK(e.accept(&raw) && !e.irq && e.reset && y700dp::route(e.port));
    raw.sequence = 3;
    raw.length--;
    CHECK(!e.accept(&raw) && e.sequence == 2);
    raw.length=kNotifyBytes;
    raw.data[14]=3;
    raw.data[20]=0x44;
    CHECK(e.accept(&raw) && y700dp::mixed(e.port));
    auto ticket=e.cable;
    raw.data[20]=4;
    ++raw.sequence;
    CHECK(e.accept(&raw) && !y700dp::route(e.port) && e.cable==ticket && y700dp::mixed(e.port));
    raw.data[20]=0x44;
    ++raw.sequence;
    CHECK(e.accept(&raw) && e.cable==ticket && y700dp::route(e.port));
    raw.data[14]=0;
    ++raw.sequence;
    CHECK(e.accept(&raw) && e.cable!=ticket);
    raw.data[14]=3;
    ++raw.sequence;
    CHECK(e.accept(&raw) && e.cable!=ticket && y700dp::mixed(e.port));
    raw.data[18]=2;
    ++raw.sequence;
    CHECK(e.accept(&raw) && !y700dp::mixed(e.port) && !y700dp::route(e.port));
    y700dp::Retry retry;
    for (unsigned ms : {500, 1000, 2000, 4000}) {
        retry.arm();
        for (unsigned elapsed=500; elapsed<ms; elapsed+=500) CHECK(!retry.tick());
        CHECK(retry.tick() && !retry.tick());
    }
    retry.arm();
    CHECK(!retry.tick() && !retry.ticks && retry.attempts == 4);
    retry.clear();
    retry.arm();
    retry.clear();
    CHECK(!retry.tick() && !retry.attempts);
}
static void routes() {
    uint8_t msg[kNotifyBytes]{12,128,0,0,2,0,0,0,0x16,0,1,0xff};
    for (unsigned orientation = 0; orientation < 3; ++orientation) {
        for (unsigned mux = 0; mux <= 4; ++mux) {
            for (unsigned pin = 0; pin <= 7; ++pin) {
                for (unsigned high = 0; high < 2; ++high) {
                    msg[13] = orientation;
                    msg[14] = mux;
                    msg[20] = pin | (high << 6);
                    PortState p{};
                    const auto event = decodePortEvent(msg, sizeof msg);
                    CHECK(event.valid);
                    portStep(p, event);
                    const bool dp4 = (pin == 3 || pin == 5) && mux == 2;
                    const bool mixed = (pin == 4 || pin == 6) && mux == 3;
                    const bool ok = orientation < 2 && high && (dp4 || mixed);
                    CHECK(y700dp::route(p) == ok);
                    const auto n = takes, r = drops;
                    y700dp::Lease lease;
                    allow = false;
                    CHECK(!lease.acquire(p));
                    lease.release();
                    CHECK(drops == r);
                    allow = true;
                    CHECK(lease.acquire(p) == ok);
                    CHECK(takes == n + (ok ? 2 : 0));
                    if (ok) {
                        CHECK(dir == orientation && lanes == (dp4 ? 4 : 2));
                        CHECK(!lease.acquire(p) && lease.current(p));
                        p.orientation ^= 1;
                        CHECK(!lease.current(p));
                        p.orientation ^= 1;
                        current = false;
                        CHECK(!lease.current(p));
                    }
                    lease.release();
                    lease.release();
                    CHECK(drops == r + ok);
                }
            }
        }
    }
}
static void buffers() {
    using namespace erhaidpext;
    CHECK(validLayout(0xfc800000, 0x2b00000, 1904, 3040, 7616, 32));
    CHECK(!validLayout(0xfc800000, 0x2b00000, 3392, 2400, 13568, 32));
    CHECK(!validLayout(0xfc800000, 0x2000000, 1904, 3040, 7616, 32));
    CHECK(!validLayout(0xfc800000, 0x2b00000, 1904, 3040, 8192, 32));
    CHECK(kFramebufferPhys >= 0xfc800000ULL + 7616 * 3040);
    CHECK(kFramebufferBPhys - kFramebufferPhys >= 1920 * 1080 * 4);
    CHECK(kFramebufferBPhys + 1920 * 1080 * 4 <= 0xff300000ULL);
    CHECK(frame(kFramebufferPhys) && frame(kFramebufferBPhys));
    CHECK(!frame(0xfd6e0000ULL) && !frame(0xe4000000ULL));
    CHECK(!frame(kFramebufferBPhys+4) && !frame(kFramebufferPhys+0x100000000ULL));
    CHECK(timingForId(1000) && timingForId(1000)->refreshHz == 60 && !timingForId(1001));
    printf("Y700 DP front=%#llx back=%#llx\n", (unsigned long long)kFramebufferPhys,
           (unsigned long long)kFramebufferBPhys);
}
static void display() {
    auto old = baseBlock(k1080p60);
    old[19] = 3;
    seal(old.data());
    EdidInfo edid{};
    CHECK(parseEdid(old.data(), old.size(), edid) == EdidStatus::Ok);
    CHECK(edid.modeCount == 1 && sameTiming(edid.modes[0].timing, k1080p60));
    for (unsigned n : {2u,4u}) {
        DpHotplug port;
        HotplugSink sink{{{kDpHbr2Khz, n}}, {{kDpHbr2Khz,n}}, {{kDpHbr2Khz,n}}, {{kDpHbr2Khz,n}}};
        sink.edid = multiBlockEdid();
        sink.edidReplies = {Aux::Defer, Aux::Timeout};
        CHECK(port.hpd(sink,true,false,n) == Hotplug::Active);
        CHECK(sink.starts == 1 && sink.edidReads == 34 && y700dp::supports(sink.runningMode));
        CHECK(sink.runningMode.horizontal.active == 1920 && sink.runningMode.pixelHz == 148500000);
        CHECK(port.hpd(sink,true,false,n) == Hotplug::Active && sink.starts == 1);
        sink.irqStatus = {0,0,0};
        sink.edid = wireEdid({baseBlock(k1080p60)});
        CHECK(port.hpd(sink,true,true,n) == Hotplug::Active && sink.starts == 2);
        CHECK(port.hpd(sink,false,false,0) == Hotplug::Disconnected);
        checkParked(port, sink);
        sink.edid = wireEdid({baseBlock(k1440p60)});
        CHECK(port.hpd(sink,true,false,n) == Hotplug::Active);
        CHECK(sink.runningMode.horizontal.active==2560 && sink.runningMode.pixelHz==241500000);
        port.hpd(sink,false,false,0);
        sink.edid = wireEdid({baseBlock(k1080p60)});
        sink.failStream = true;
        CHECK(port.hpd(sink,true,false,n) == Hotplug::StreamFailed);
        checkParked(port, sink);
        CHECK(sink.teardowns == 4);
    }
}
static void monitors() {
    auto direct = [](std::vector<uint8_t> bytes, uint32_t clock) {
        DpHotplug h;
        HotplugSink sink{{{kDpHbr2Khz, 4}}};
        sink.edid = bytes;
        CHECK(h.hpd(sink, true, false, 4) == (clock ? Hotplug::Active : Hotplug::NoMode));
        CHECK(sink.runningMode.pixelHz == clock);
        h.hpd(sink, false, false, 4);
        checkParked(h, sink);
    };
    DpTiming t = k1080p60;
    t.pixelKhz = 148350; // nominal 59.94
    direct(wireEdid({baseBlock(t)}), 148350000);
    t.pixelKhz = 148500;
    t.vBlank = 270; // 50 Hz
    direct(wireEdid({baseBlock(t)}), 148500000);
    const DpTiming rb{138500,1920,160,48,32,1080,31,3,5,true,false};
    direct(wireEdid({baseBlock(rb)}), 138500000);
    auto legacy = baseBlock(k1440p60, 1);
    legacy[19] = 3;
    legacy[24] = 0;
    std::fill_n(legacy.begin()+54,18,0);
    legacy[57] = 0xfc;
    seal(legacy.data());
    Block cta{2,3,6,0,0x41,16};
    seal(cta.data());
    direct(wireEdid({legacy,cta}),148500000);

    DpHotplug h;
    HotplugSink sink{{{kDpHbr2Khz, 2}}};
    sink.caps[5] = 0x15;
    sink.sinkCount = 0;
    sink.edid = wireEdid({baseBlock(k1080p60)});
    CHECK(h.hpd(sink,true,false,2) == Hotplug::NoSink);
    checkParked(h, sink);
    h.hpd(sink,false,false,0); // worker releases route on failure
    y700dp::Retry retry;
    retry.arm();
    sink.sinkCount = 1;
    CHECK(retry.tick() && h.hpd(sink,true,false,2) == Hotplug::Active);
    CHECK(sink.starts == 1 && h.hpd(sink,false,false,0) == Hotplug::Disconnected);
    checkParked(h, sink);

    EdidInfo edid{};
    edid.modeCount = 20;
    for (unsigned i=0;i<19;++i) edid.modes[i].timing = k4k60Rb;
    edid.modes[19].timing = k1080p60;
    y700dp::filterModes(edid);
    CHECK(edid.modeCount == 2 && sameTiming(edid.modes[0].timing,k4k60Rb) &&
          sameTiming(edid.modes[1].timing,k1080p60));
}
static void paddedDisplayId() {
    // Synthetic 1440p sink. Prefer the tested CTA VIC 16 on initial plug.
    Block cta{2, 3, 6, 0, 0x41, 16};
    seal(cta.data());
    const auto timing = displayIdTimingBlock(false);
    Block id{0x70, 0x12, 121, 0, 0, 0x03, 0, 80};
    for (unsigned i = 0; i < 4; ++i)
        std::copy_n(timing.begin() + 8, 20, id.begin() + 8 + i * 20);
    // The 83-byte Type I block leaves 38 zero bytes before the inner checksum.
    sealDisplayId(id);
    const auto wire = [&](const Block &section) {
        return wireEdid({baseBlock(k1440p60, 2), cta, section});
    };
    DpHotplug port;
    HotplugSink sink{{{kDpHbr2Khz, 4}}};
    sink.edid = wire(id);
    EdidInfo info{};
    CHECK(sink.edid.size() == 384);
    CHECK(parseEdid(sink.edid.data(), sink.edid.size(), info) == EdidStatus::Ok);
    CHECK(info.modeCount == 6 && info.hasVic(16));
    for (unsigned i = 2; i < 6; ++i) CHECK(sameTiming(info.modes[i].timing, k1440p60));
    CHECK(port.hpd(sink, true, false, 4) == Hotplug::Active);
    CHECK(sink.edidReads == 24 && sink.starts == 1 && y700dp::supports(sink.runningMode));
    CHECK(port.probe().blocks == 3 && port.probe().edid == unsigned(EdidStatus::Ok) &&
          port.probe().vic16 == 1 && port.probe().training == unsigned(DpTrainStatus::Trained));
    CHECK(sink.runningMode.horizontal.active == 1920 && sink.runningMode.vertical.active == 1080);
    CHECK(sink.runningMode.pixelHz == 148500000 && sink.runningMode.horizontal.total == 2200 &&
          sink.runningMode.vertical.total == 1125);
    CHECK(port.hpd(sink, false, false, 0) == Hotplug::Disconnected);
    CHECK(port.probe().blocks == 0 && port.probe().training == 255);
    checkParked(port, sink);

    auto reject = [&](const std::vector<uint8_t> &bytes, EdidStatus expected) {
        CHECK(parseEdid(bytes.data(), bytes.size(), info) == expected && !info.modeCount);
        DpHotplug h;
        HotplugSink badSink{{{kDpHbr2Khz, 4}}};
        badSink.edid = bytes;
        CHECK(h.hpd(badSink, true, false, 4) == Hotplug::BadEdid);
        CHECK(h.probe().edid == unsigned(expected) && h.probe().training == 255);
        CHECK(!badSink.starts && !badSink.attempt && badSink.teardowns == 1);
        checkParked(h, badSink);
    };
    auto bad = id;
    bad[127] ^= 1;
    reject(wire(bad), EdidStatus::BadChecksum);
    bad = id;
    bad[126] ^= 1;
    seal(bad.data()); // Only the inner checksum fails.
    reject(wire(bad), EdidStatus::BadChecksum);
    bad = id;
    bad[4] = 1; // Product type zero cannot head a chain, even with a valid continuation.
    sealDisplayId(bad);
    reject(wireEdid({baseBlock(k1440p60, 3), cta, bad, id}), EdidStatus::BadExtension);
    bad = id;
    bad[125] = 1;
    sealDisplayId(bad);
    reject(wire(bad), EdidStatus::BadExtension);
    bad = id;
    bad[2] = 82; // The last Type I timing runs one byte past the payload.
    bad[126] = 0;
    sealDisplayId(bad);
    reject(wire(bad), EdidStatus::BadExtension);
    sink.edid.pop_back();
    CHECK(parseEdid(sink.edid.data(), sink.edid.size(), info) == EdidStatus::InvalidSize);
    CHECK(port.hpd(sink, true, false, 4) == Hotplug::EdidAuxError);
    CHECK(sink.starts == 1 && sink.teardowns == 2);
    checkParked(port, sink);
}
static void comboColdReset() {
    using y700dp::ComboState;
    // R3.1 reads byte-wide QMP registers replicated across a 32-bit word.
    const ComboState repeated{0x01010101, 0x01010101, 0, 0, 0x88000001u,
                              0x01010101, 0x48484848, 0, 0x0d};
    const ComboState narrow{1, 1, 0, 0, 0x88000000u, 1, 0x48, 0, 9};
    for (auto state : {repeated, narrow}) {
        CHECK(state.allowCold(4, false));
        CHECK(!state.allowCold(4, true));
        for (unsigned n : {0u, 1u, 2u, 3u, 5u, ~0u})
            CHECK(!state.allowCold(n, false));
        for (auto reg : {&ComboState::mode, &ComboState::reset, &ComboState::swi,
                         &ComboState::ovrd, &ComboState::pcsReset, &ComboState::pcsStatus,
                         &ComboState::pcsStart, &ComboState::pipe, &ComboState::usb}) {
            auto bad = state;
            bad.*reg = ~0u;
            CHECK(!bad.allowCold(4, false));
            if (reg == &ComboState::pipe || reg == &ComboState::usb) continue;
            for (unsigned shift : {8u, 16u, 24u}) {
                bad = state;
                bad.*reg ^= 1u << shift;
                CHECK(!bad.allowCold(4, false));
            }
        }
    }
    auto reject = [&](uint32_t ComboState::*reg, uint32_t value) {
        auto bad = narrow;
        bad.*reg = value;
        CHECK(!bad.allowCold(4, false));
    };
    for (auto reg : {&ComboState::mode, &ComboState::reset, &ComboState::pcsReset}) {
        reject(reg, 0); // Released COM reset follows the existing warm path.
        reject(reg, 2);
        reject(reg, 3);
        reject(reg, 0x81);
    }
    for (auto reg : {&ComboState::swi, &ComboState::ovrd, &ComboState::pcsStart}) {
        reject(reg, 1);
        reject(reg, 0x80);
    }
    reject(&ComboState::pcsStatus, 0x08);
    reject(&ComboState::pcsStatus, 0x3f);
    reject(&ComboState::pcsStatus, 0xff);
    reject(&ComboState::pipe, 0x08000000);
    reject(&ComboState::pipe, 0x08000001);
    reject(&ComboState::usb, 1);
    reject(&ComboState::usb, 8);
    reject(&ComboState::usb, 0x109);
    auto idle = narrow;
    idle.pcsStatus = 0x40;
    CHECK(idle.allowCold(4, false));
    // Readback failures and successful disconnects use the same rollback.
    using namespace sm8750dp;
    for (unsigned typec : {2u,3u}) for (int fault=-1; fault<6; ++fault) {
        uint32_t regs[8]={1,1,0,0,0x80,0,0,0};
        unsigned count=0, checks=0;
        auto write=[&](uint32_t reg,uint32_t value) {
            CHECK(reg<=0x1c && reg%4==0);
            if (count==0) CHECK(reg==kHwComPowerDown && value==1);
            if (count==1) CHECK(reg==kHwComResetOvrd && value==15);
            if (count==6) CHECK(reg==kHwComSwReset && value==0);
            if (count==7) CHECK(reg==kHwComSwReset && value==1);
            regs[reg/4]=value;
            ++count;
        };
        auto read=[&](uint32_t reg) {
            if (int(checks++)==fault) return ~0u;
            return regs[reg/4]*0x01010101u;
        };
        CHECK(y700dp::startCold(write,read,typec)==(fault<0));
        CHECK(count==7 && regs[0]==2 && !regs[1] && regs[4]==typec && regs[7]==12);
        y700dp::restoreCold(write,0x80808080u,0);
        CHECK(count==13 && regs[0]==1 && regs[1]==1 && !regs[2] && !regs[3] &&
              regs[4]==0x80 && !regs[7]);
    }
}
static void phyPower() {
    CHECK(y700dp::clockAccessible(0x88000003u));
    CHECK(!y700dp::clockAccessible(0x88000001u) && !y700dp::clockAccessible(~0u));
    CHECK(y700dp::displayAvailable(0x80000000u,0x88000003u,0x08000001u));
    CHECK(!y700dp::displayAvailable(0x80000000u,0x88000003u,0x88000001u));
    CHECK(!y700dp::displayAvailable(~0u,0x08000001u,0x08000001u));
    using namespace sm8750hw;
    struct Power {
        uint32_t ref = 0x40, g = 0x400000 | kGdscSwCollapse, cfg = 0;
        unsigned refWrites = 0, gccWrites = 0, elapsed = 0;
        bool stuck = false;
        uint32_t tcsrUsb3() { return ref; }
        void tcsrUsb3Write(uint32_t v) { ++refWrites; if (!stuck) ref = v; }
        uint32_t gcc(uint32_t offset) {
            if (offset == kGccUsb3PhyGdsc) return g;
            CHECK(offset == kGccUsb3PhyGdsc + kGdscCfgOff);
            return cfg;
        }
        void gccWrite(uint32_t offset, uint32_t v) {
            ++gccWrites;
            CHECK(offset == kGccUsb3PhyGdsc);
            CHECK(v == ((g & ~kGdscSwCollapse) | kGdscRetainFf));
            g = v;
        }
        void udelay(uint32_t us) {
            elapsed += us;
            if (!stuck && elapsed >= 60) cfg = kGdscPowerUpComplete;
        }
    } h;
    CHECK(y700dp::phyPower(h));
    CHECK(h.ref == 0x41 && h.g == (0x400000 | kGdscRetainFf));
    CHECK(y700dp::phyPower(h));
    CHECK(h.refWrites == 1 && h.gccWrites == 1 && h.elapsed == 60);
    h = {};
    h.stuck = true;
    CHECK(!y700dp::phyPower(h) && !h.gccWrites);
    h.ref |= 1;
    CHECK(!y700dp::phyPower(h) && h.gccWrites == 1);
    CHECK(h.elapsed == sm8750usb::kSleepGdscPollUs);
}
int main() {
    registration();
    monitors();
    paddedDisplayId();
    testModeBudgetY700();
    testSplitPlanY700();
    testMenuY700();
    testUltraY700();
    testCopyY700();
    comboColdReset();
    phyPower();
    routes();
    buffers();
    display();
    testEdidTimings();
    testMalformedEdid();
    testHdmiVsdb();
    testDisplayId();
    testModeBudget();
    testTrainSuccess();
    testTrainFallback();
    testTrainErrors();
    testReceiverCaps();
    testMsaTu();
    testBandwidthMatrix();
    testExternalModes();
    testHpdIrq();
    testQmpTables();
    printf("Y700 DP snapshot, PM join, retry, direct USB-C, PHY, routes, leases, buffers, EDID, AUX, training, IRQ and rollback: %s\n", failures ? "FAIL" : "PASS");
    return failures != 0;
}
