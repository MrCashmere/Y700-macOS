// SPDX-License-Identifier: BSD-2-Clause-Patent
// Use upstream's synthetic AUX sink and EDID wire fixtures. Exercise the
// Y700 policy separately from the generic model's different mode assumptions.
#define main genericDpTests
#include "tests/dp_d0_host.cpp"
#undef main
#include <Y700Dp.h>
#include <Y700PhyPower.h>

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
        CHECK(port.hpd(sink,true,false,n) == Hotplug::NoMode);
        checkParked(port, sink);
        port.hpd(sink,false,false,0);
        sink.edid = wireEdid({baseBlock(k1080p60)});
        sink.failStream = true;
        CHECK(port.hpd(sink,true,false,n) == Hotplug::StreamFailed);
        checkParked(port, sink);
        CHECK(sink.teardowns == 4);
    }
}
static void phyPower() {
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
    printf("Y700 DP PHY, routes, leases, buffers, EDID, AUX, training, IRQ and rollback: %s\n", failures ? "FAIL" : "PASS");
    return failures != 0;
}
