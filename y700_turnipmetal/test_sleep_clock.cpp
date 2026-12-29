// SPDX-License-Identifier: BSD-2-Clause-Patent
// Use real PowerKit PBM requests. Only the clocks, IOKit and unrelated worker calls are simulated.
#include "replay.inc"
#include "ChargeModel.h"
#include "PanReconnect.h"
#include "DataView.h"
#include "UsbcWake.h"
#include "PenLink.h"
#include "ErhaiPowerBoard.h"
struct IOService { void removeProperty(const char *) {} };
using IOLock=int;
using event_t=void *;
using wait_result_t=int;
enum { THREAD_UNINT, THREAD_CONTINUE_NULL, TIMEOUT_URGENCY_SYS_CRITICAL, kMillisecondScale };
static bool locked;
static void IOLockLock(IOLock *) { assert(!locked); locked=true; }
static void IOLockUnlock(IOLock *) { assert(locked); locked=false; }
static void IOLockFree(IOLock *) { assert(false); }
static void IOLockSleep(IOLock *,bool *,int) { assert(false); }
static void IOLockWakeup(IOLock *,bool *,bool) { assert(locked); }
static unsigned pass,errors,generation=7;
static uint64_t active,suspended,preempt;
static uint64_t mach_absolute_time() { return active*1000; }
[[maybe_unused]] static uint64_t mach_continuous_time() {
    const auto value=(active+suspended)*1000;
    active+=preempt;
    preempt=0;
    if (pass==5) return mach_absolute_time()-1;
    return value;
}
static void absolutetime_to_nanoseconds(uint64_t ticks,uint64_t *ns) { *ns=ticks*1000; }
static void clock_interval_to_deadline(unsigned delay,int,uint64_t *end) { *end=active+delay; }
static void assert_wait_deadline_with_leeway(event_t,int,int,uint64_t,int) { assert(locked); }
#include "state.inc"
extern "C" uint32_t sm8750_qrtr_charger_pd(uint32_t *g) { assert(!locked); *g=generation; return pdUp; }
static unsigned resets[3];
extern "C" void y700_port_status(unsigned id,unsigned flags) {
    assert(!locked && (id==1 || id==2) && !flags);
    ++resets[id];
}
static Sm8750UsbcObservation observation;
static unsigned observationPD,observationGeneration;
static UsbcWakeTracker usbcWakeTracker;
static UsbcWakeSlot usbcWake;
static struct { PenHboostBridge bridge; } penLink;
static struct { PumpStatus status; } pumpLink;
extern "C" void y700_pan_reset() { assert(!locked); }
extern "C" int y700_receive(Sm8750ChargeContract *,uint64_t,const uint8_t *,uint32_t) { assert(false); }
extern "C" int y700_dp_attached() { assert(false); }
extern "C" int y700_dp_alt_mode() { assert(false); }
extern "C" int y700_dp_snapshot(Sm8750PortEvent *) { assert(false); }
extern "C" uint32_t sm8750_port_seen() { assert(false); }
extern "C" unsigned sm8750_port_publish(const uint8_t *,uint32_t) { assert(false); }
static void IOLog(const char *,...) { assert(false); }
static void dispatchPen(const Frame &) { assert(false); }
static void wakePen() {}
static void publishCharge(uint64_t) { assert(!locked); }
static void clearMeasurements() {}
static void connector(uint64_t) {}
static void invalidate() {}
static void flag(const char *,bool) {}
static void number(const char *,uint64_t,unsigned=32) {}
[[maybe_unused]] static void syncDockIdle() { assert(!locked); }
[[maybe_unused]] static void syncUsbRoute() { assert(!locked); }
static void feedPump(uint64_t) {}
static void pumpPen(bool,uint64_t) {}
static void publishPresence() {}
static void pump(uint64_t);
static void advance();
static void IOLockSleepDeadline(IOLock *,bool *,uint64_t,int) { assert(locked); advance(); }
static void thread_block(int) { assert(!locked); advance(); }
#include "worker.inc"

struct Done {};
static uint64_t original;
static Replay fixture;
static void expect(bool ok,const char *why) {
    if (!ok) { ++errors; std::fprintf(stderr,"FAIL pass %u: %s\n",pass,why); }
}
static void advance() {
    ++active;
    switch (++pass) {
    case 1: preempt=250; break;
    case 2: active+=5000; break; // scheduler delay, both clocks advance
    case 3: suspended+=99; break;
    case 4: {
        ++suspended;
        Frame &packet=runtime.inbox[0];
        packet.size=24;
        packet.epoch=session.epoch;
        packet.pd=session.pd;
        memcpy(packet.bytes,fixture.rx,packet.size);
        runtime.count=1;
        break;
    }
    case 5: break;
    case 6: suspended-=250; break;
    case 7: suspended+=250; break;
    case 8: suspended+=42819; preempt=250; break;
    case 9: break;
    case 11: ++generation; suspended+=1000; break;
    default: assert(false);
    }
}
static void pump(uint64_t now) {
    assert(!locked && now==active);
    auto &c=session.contract;
    const unsigned wakes=(pass>=4)+(pass>=8)+(pass>=10)+(pass>=11);
    expect(y700charge.inputGeneration==original+wakes,"wrong wake count");
    expect(session.reserveAfterWake == (pass==4 || pass==8 || pass==10),
           "reserve reset must follow a genuine wake, not a scheduling delay or a PMIC restart");
    session.reserveAfterWake = false; // emulate a successful sample in the next loop
    if (pass==11) {
        expect(session.pd==generation && session.subscribe && !session.port.in_flight &&
               resets[1]==2 && resets[2]==2,"PMIC restart did not supersede wake");
        throw Done{};
    }
    expect(session.deadline==20000,"battery deadline moved");
    if (pass<8) {
        expect(c.sent_ms==11 && c.command_ms==12 && c.poll_ms==13 &&
               c.notify_ms==14 && c.reset_ms==15,"UCSI timestamp moved");
    }
    expect(session.port.in_flight==1,"unanswered PAN request erased");
    if (pass==3) {
        fixture.now=now;
        assert(fixture.send(1));
        fixture.refresh();
        assert(pagani_bm_next(&fixture.b,fixture.tx)==24);
        fixture.prepareReply();
        session.battery=fixture.b;
        y700charge=fixture.c;
        original=y700charge.inputGeneration;
        memcpy(session.readAt,fixture.times,sizeof session.readAt);
        active=fixture.now;
        assert(currentChargeWrite(session));
    }
    if (pass==4) {
        expect(!currentChargeWrite(session),"old write still authorized after sleep");
        assert(session.battery.last_set_done!=session.setDone);
        chargeStep(now,false,refreshNow);
        expect(!y700charge.fccReadback && y700charge.mismatch,"late SET success crossed sleep");
        expect(!y700charge.valid && !y700charge.inputKnown && refreshNow,"stale input survives wake");
        expect(!session.refresh && !session.slowRefresh && !session.contractRefresh,"missing fresh reads");
        for (auto at:session.readAt) if (at) {expect(false,"previous PBM read still fresh"); break;}
        expect(!session.wire.confirmed && !session.wire.probe && session.wire.lastCheck==now,"stale PAN proof");
        expect(!resets[1] && !resets[2],"healthy link treated as unplug");
    }
    if (pass==7) {
        sm8750_contract_timeout(&c,now);
        relinkMs=30000;
        relinkAt=now+relinkMs;
        pagani_bm_refresh(&session.battery,1);
        assert(session.battery.cursor<PbmFields);
        session.model.pumpWant.session=true;
    }
    if (pass>=8) {
        expect(resets[1]==1 && resets[2]==1 && !c.quarantined && c.linked &&
               c.stage==Sm8750ContractProbe && !relinkAt && !relinks && relinkMs==30000,
               "quarantined link not rebuilt once or lost its backoff");
        expect(y700charge.discardBatch,"partial battery cycle not discarded");
    }
    if (pass==9) {
        // No deadline sleep between these passes: the callback already signalled.
        runtime.wake=true;
        suspended+=100;
        ++pass;
    }
}
int main() {
    IOService service;
    runtime.service=&service;
    runtime.registered=runtime.up=session.ready=true;
    runtime.channel=reinterpret_cast<Sm8750AdspChannel *>(&runtime);
    runtime.epoch=session.epoch=2;
    session.pd=7;
    session.deadline=20000;
    session.refresh=session.slowRefresh=session.contractRefresh=10000;
    session.port.in_flight=1;
    session.wire.probe=session.wire.confirmed=10;
    auto &c=session.contract;
    c.linked=c.initialized=1;
    c.sent_ms=11; c.command_ms=12; c.poll_ms=13; c.notify_ms=14; c.reset_ms=15;
    suspended=1234;
    active=100;
    try {worker(nullptr,0);} catch (Done &) {}
    assert(pass==11 && !locked);
    if (errors) return 1;
    puts("PASS generated worker, uptime deadlines, 99/100 ms, rollback, second wake, PBM and PAN");
}
