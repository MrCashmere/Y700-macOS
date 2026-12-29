// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// The real GC08A8/FW-independent overlay with RAM timing, DMA and PMIC models.
#include "model.h"
#include "camera-admission.inc"

enum class Case { normal, late, cancelled, secondStall, timeout, railError, firstFrame, rear };
static void runCase(Case scenario) {
    Rig r;
    const bool rear = scenario == Case::rear;
    r.b.mclkNeedsCameraXo = r.b.mclkNeedsTitan = true;
    r.b.strictWmOff = true;
    r.b.scene[rear ? 0 : 1] = 90;
    Survey survey = r.survey();
    PowerOptions po;
    Session<TestOps> session(r.ops,po);
    StreamOptions opt;
    opt.live = true;
    opt.pollUs = 1000;
    opt.firstFrameMs = 150;
    r.ops.liveLimit = 6;
    unsigned armed = 0;
    r.b.aupHook = [&](uint32_t){ ++armed; };
    if (scenario == Case::firstFrame) r.b.sensorMute = true;
    if (scenario == Case::timeout || scenario == Case::railError) r.ops.muteAfter = 3;
    uint64_t atThird = 0;
    r.b.frameHook = [&](unsigned frame, bool before) {
        if (before) return;
        if (frame == 3) {
            atThird = r.b.now;
            if (scenario == Case::railError) refusePmic = true;
            if (scenario == Case::cancelled) r.ops.cancelAtUs = r.b.now + 100000;
            if (scenario == Case::late || scenario == Case::cancelled ||
                scenario == Case::secondStall || rear) r.b.nextFrameAt += 210000;
        }
        if (frame == 4 && scenario == Case::secondStall) r.b.nextFrameAt += 210000;
    };
    Stream<TestOps> stream(r.ops,session,opt);
    const auto &res = stream.run(rear ? Sensor::rear : Sensor::front,r.loader,r.pmic,r.so,survey);
    refusePmic = false;
    const bool clean = scenario == Case::normal || scenario == Case::late || scenario == Case::cancelled;
    CHECK(latched(&res) == !clean);
    CHECK(res.ok == clean && res.cleanOff == clean && res.bufferFreed == clean);
    CHECK(res.liveTargets == 1 && !r.b.aupWhilePending && armed == res.bufDone + unsigned(!clean));
    CHECK(res.waitedForLateFrame == (!rear && scenario != Case::firstFrame && scenario != Case::normal));
    if (clean) {
        CHECK(r.ops.liveFrames == (scenario == Case::cancelled ? 3u : 6u));
        CHECK(!res.frontParked && r.b.frees == 1 && !r.b.titan());
        CHECK(!r.b.pinHigh(7) && !r.b.mclkRunning(4) && !pmicRegs[14]);
        verify(r.b);
    } else {
        CHECK(res.failure == (scenario == Case::firstFrame ? StreamFailure::noFrame : StreamFailure::frameTimeout));
        CHECK(r.ops.logIndex("dma quarantine") >= 0 && !r.b.frees && r.b.titan() && !r.b.smmuHeld);
        if (!rear) {
            CHECK(!r.b.pinHigh(7) && !r.b.mclkRunning(4));
            CHECK(res.frontParked == (scenario != Case::railError));
            CHECK(bool(pmicRegs[14]) == (scenario == Case::railError));
        }
        if (scenario == Case::secondStall) CHECK(r.ops.liveFrames == 4 && r.b.now - atThird < 500000);
        if (scenario == Case::timeout || scenario == Case::railError)
            CHECK(r.ops.liveFrames == 3 && r.b.now - atThird >= 300000 && r.b.now - atThird < 355000);
        if (rear) CHECK(r.ops.liveFrames == 3 && r.b.now-atThird < 225000);
        std::memset(pmicRegs+1,0,sizeof pmicRegs-1); // a fresh machine after each quarantine
    }
    std::printf("FC camera case %d, delivered=%u armed=%u done=%u waited=%u parked=%u clean=%u\n",
                int(scenario),r.ops.liveFrames,armed,res.bufDone,res.waitedForLateFrame,res.frontParked,res.cleanOff);
}
int main() {
    CHECK(!latched(nullptr));
    for (int bits=0; bits<8; ++bits) CHECK(cancel(bits&1, bits&2, bits&4) == (bits != 0));
    StreamResult stopped{};
    stopped.cleanOff = true;
    CHECK(!latched(&stopped));
    stopped.failure = StreamFailure::guard;
    CHECK(latched(&stopped));
    stopped.failure = StreamFailure::none;
    stopped.fault.fsr = iova::kFsrFaults;
    CHECK(latched(&stopped));
    for (auto scenario : {Case::normal, Case::late, Case::cancelled, Case::secondStall,
                          Case::timeout, Case::railError, Case::firstFrame, Case::rear}) runCase(scenario);
    return failures ? 1 : 0;
}
