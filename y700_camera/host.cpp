// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "model.h"
#include <array>

static void checkReleased(const Board &b) {
    CHECK(!b.pinHigh(7) && !b.pinHigh(11) && !b.pinHigh(126));
    CHECK(!b.mclkRunning(3) && !b.mclkRunning(4) && !b.titan());
    CHECK(!b.windowLive() && b.allocs == b.frees && !b.smmuHeld && !b.cciStarts);
    CHECK(!b.mclkPllConfigWrites);
    for (unsigned i = 1; i < sizeof pmicRegs; ++i) CHECK(!pmicRegs[i]);
    verify(b);
}
static void streamCase(bool rear, bool padded, int fault) {
    Rig r;
    r.b.mclkNeedsCameraXo = r.b.mclkNeedsTitan = true;
    r.b.framePadded = padded;
    r.b.strictWmOff = true;
    r.b.scene[rear ? 0 : 1] = 90;
    if (fault == 1) r.b.dmaFail = true;
    if (fault == 2) r.b.csidResetStuck = true;
    if (fault == 3) r.b.sensorMute = true;
    if (fault == 4) r.b.memPa = 0;
    if (fault == 5) r.b.blankFirst = true;
    if (fault == 6) r.b.rearSlave.noLens = true;
    if (fault == 7) (rear ? r.b.rearSlave : r.b.frontSlave).wrongMode = true;
    if (fault == 8) r.ops.denyGcc = true;
    Survey survey = r.survey();
    PowerOptions po;
    Session<TestOps> session(r.ops,po);
    StreamOptions opt;
    opt.live = true;
    opt.pollUs = 2000;
    opt.antiBandingHz = 50;
    opt.firstFrameMs = 150;
    r.ops.liveLimit = rear && padded && (fault == 0 || fault == 6) ? 22 : 3;
    Stream<TestOps> stream(r.ops,session,opt);
    const auto &res=stream.run(rear ? Sensor::rear : Sensor::front,r.loader,r.pmic,r.so,survey);
    if (fault && fault != 5 && fault != 6) {
        CHECK(!res.ok && res.failedStep);
        if (fault == 7) CHECK(res.failure == StreamFailure::table && !res.streamed && !r.b.allocs);
        if (fault == 8) CHECK(!r.ops.gccUnlocks && !r.b.allocs);
        if (fault == 3) {
            CHECK(res.failure == StreamFailure::noFrame && !res.bufferFreed && !res.cleanOff);
            CHECK(r.ops.logIndex("dma quarantine") >= 0 && r.b.frees == 0 && !r.b.smmuHeld);
            for (const auto &v : r.b.violations) CHECK(v == "WM disabled with a queued address");
            // A fresh fixture emulates reboot after DMA quarantine.
            std::memset(pmicRegs + 1, 0, sizeof pmicRegs - 1);
            return;
        }
    } else {
        CHECK(res.ok && res.cleanOff && res.bufferFreed && r.b.frees==1);
        CHECK(res.width == (rear ? 4080u : 3264u));
        CHECK(res.height == (rear ? 3072u : 2448u));
        CHECK(res.liveBytes == (rear ? (padded ? 5104u : 5100u) * 3072 : 4080u * 2448));
        CHECK(res.liveTargets==1 && r.ops.liveFrames==r.ops.liveLimit && !r.b.smmuFaults);
        CHECK(r.b.railOn(kRailCsiphy1p2) && r.b.railOn(rear ? kRailL1f : kRailL3i));
        const auto &slave = rear ? r.b.rearSlave : r.b.frontSlave;
        CHECK(slave.reg.count(0x0100) && slave.reg.at(0x0100)==0);
        CHECK(slave.reg.count(0x0104) && slave.reg.at(0x0104)==0);
        CHECK(slave.writes >= (rear ? 650u : 438u));
        if (fault == 6) {
            CHECK(!slave.vcmRegs[2] && r.ops.logIndex("Y700 GT9764 absent") >= 0);
        } else if (rear) {
            CHECK(slave.vcmRegs[2]==2 && slave.vcmRegs[6]==0x40 && slave.vcmRegs[7]==0x7c);
            CHECK(slave.vcmRegs[3]==2 && slave.vcmRegs[4]==0);
        }
    }
    checkReleased(r.b);
}

static void sensorCase(bool rear, int fault) {
    Rig r;
    const Sensor which = rear ? Sensor::rear : Sensor::front;
    if (fault == 1) r.b.rearAbsent = r.b.frontAbsent = true;
    if (fault == 2) { r.b.frontSlave.reg[0x03f1]=0; r.b.rearSlave.reg[1]=0; }
    if (fault == 3) pmicRegs[0] = 0;
    if (fault == 4) r.b.vrmFail = kRailCsiphy1p2;
    if (fault == 5) refusePmic = true;
    if (fault == 6) r.b.sdaStuck = true;
    if (fault == 7) pmicRegs[14] = 0x81;
    if (fault == 8) r.b.titanStuck = true;
    if (fault == 9) r.b.noCmdDb[rear ? kRailL1f : kRailL3i] = true;
    if (fault == 10) {
        r.b.r[kGcc+kGccCameraAhb] = kCbcrClkOff;
        r.ops.denyGcc = true;
    }
    auto res = r.run(which,PowerOptions{});
    if (!fault && !res.idOk) for (auto &s : r.ops.notes) puts(s.c_str());
    CHECK(res.idOk == !fault);
    if (!fault) CHECK(res.cleanOff && res.id==(rear ? 0x38ee : 0x08a8) && res.mclkHz==19200000);
    if (fault == 2) CHECK(res.failure==Failure::idMismatch);
    if (fault == 10) CHECK(!r.ops.gccUnlocks && res.failure==Failure::gcc && !res.writes);
    if (fault == 7) { CHECK(pmicRegs[14]==0x81); pmicRegs[14]=0; }
    refusePmic = false;
    pmicRegs[0] = 0x82;
    checkReleased(r.b);
}

static void testFocus() {
    struct Lens {
        unsigned pos=512, writes=0;
        bool focus(unsigned p) { pos=p; ++writes; return true; }
    } lens;
    erhaicamera::Focus af;
    std::array<uint8_t, 40*16> img;
    for (unsigned i=0; i < 30; ++i) {
        img.fill(90);
        if (lens.pos==608) for (unsigned j=2; j<img.size(); j+=5) img[j]=180;
        CHECK(af.sample(lens,img.data(),40,32,16));
    }
    CHECK(lens.pos == 608 && lens.writes == 6);
}

int main() {
    for (bool rear : {false,true}) {
        for (int f=0; f<=10; ++f) sensorCase(rear,f);
        for (int f=0; f<5; ++f) streamCase(rear,true,f);
        for (int f=7; f<=8; ++f) streamCase(rear,true,f);
        if (rear) {
            streamCase(true,false,0);
            streamCase(true,false,5);
            streamCase(true,true,5);
            streamCase(true,true,6);
        }
    }
    testFocus();
    if (failures) { printf("%d camera test failures\n", failures); return 1; }
    puts("PASS Y700 dual sensor IDs, power/clock order, I2C register tables, RAW10 CSIPHY/CSID, DMA, leases, focus and teardown");
}
