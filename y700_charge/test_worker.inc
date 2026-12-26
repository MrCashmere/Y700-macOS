// SPDX-License-Identifier: BSD-2-Clause-Patent
// Include the same worker implementation compiled into ErhaiPower. No IOKit
// or GLINK access. Mock only the OS objects, credentials, lock and clock.
#include <map>
#include <string>
namespace chargeworker {
using UInt32 = uint32_t;
using vm_size_t = unsigned long;
enum IOReturn { kIOReturnSuccess, kIOReturnBadArgument, kIOReturnUnsupported,
                kIOReturnNotPrivileged, kIOReturnNotReady };
enum class CallerPrivilege {None, Console, Root};
enum { kMillisecondScale, THREAD_UNINT, kIOMessageSystemWillPowerOff, kIOMessageSystemWillRestart };
constexpr uint32_t pdUp = 0x1fffffff;
static CallerPrivilege who;
static CallerPrivilege callerPrivilege(int) {return who;}
static int current_task() {return 0;}
struct OSObject {virtual ~OSObject() = default;};
struct OSNumber : OSObject {
    uint64_t value = 0;
    uint64_t unsigned64BitValue() const {return value;}
};
struct OSDictionary : OSObject {
    std::map<std::string,OSObject*> fields;
    size_t getCount() const {return fields.size();}
    OSObject *getObject(const char *key) const {
        auto it=fields.find(key);
        return it==fields.end() ? nullptr : it->second;
    }
};
#define OSDynamicCast(t,o) dynamic_cast<t *>(o)
static std::map<std::string,uint64_t> ints;
static std::map<std::string,std::string> labels;
static bool locked, refreshNow, pdStop, notified, unconfirmed;
struct IOService {
    void setProperty(const char *key,const char *value) {assert(!locked); labels[key]=value;}
    void removeProperty(const char *key) {assert(!locked); ints.erase(key);}
};
static void flag(const char *key, bool value) {assert(!locked); ints[key]=value;}
static void number(const char *key,uint64_t value,unsigned=32) {assert(!locked); ints[key]=value;}
static IOService io;
static uint32_t generation = 7;
static uint32_t sm8750_qrtr_charger_pd(uint32_t *out) {
    assert(!locked);
    *out=generation;
    return pdUp;
}
static uint64_t clockMs;
static uint64_t uptimeMs() {return clockMs;}
static void clock_interval_to_deadline(int amount,int,uint64_t *out) {*out=clockMs+amount;}
static void IOLockLock(int) {assert(!locked);locked=true;}
static void IOLockUnlock(int) {assert(locked);locked=false;}
static void IOLockWakeup(int,bool *,bool) {assert(locked);}
static void IOLockSleepDeadline(int,bool *,uint64_t end,int) {assert(locked);clockMs=end;}
static void signal() {assert(locked);notified=true;}
static void IOLog(const char *) {assert(!locked);unconfirmed=true;}
static BoardCharge y700charge;
static struct Session {
    PbmState battery;
    uint64_t readAt[PbmFields];
    Sm8750ChargeContract contract;
    uint32_t setDone, pd, epoch;
    bool ready;
} session;
static struct {
    int lock;
    IOService *service;
    uint32_t epoch;
    bool up;
} runtime;
#include "Worker.inc"
#undef OSDynamicCast

static void load(Replay &x) {
    session={};
    y700charge=x.c;
    session.battery=x.b;
    memcpy(session.readAt,x.times,sizeof x.times);
    session.ready=true;
    session.epoch=3;
    session.pd=generation;
    runtime={1,&io,session.epoch,true};
    clockMs=x.now;
    pdStop=refreshNow=notified=unconfirmed=false;
    publishCharge(clockMs);
}

static void requestMatrix() {
    // These are the exact property sets received by the staged IOService.
    // The displayed USB route is never authority to change a charge mode.
    const char *keys[]={"elden-charge-mode", "elden-clear-fw-charge-ctrl",
                        "elden-clear-input-generation", "erhai-charge-limit",
                        "erhai-input-suspend", "Y700DataRoute"};
    unsigned attempts=0, accepted=0;
    for (bool enabled : {false,true}) {
        Replay source(enabled);
        for (auto caller : {CallerPrivilege::None, CallerPrivilege::Console, CallerPrivilege::Root})
        for (unsigned mask=0; mask<64; ++mask) for (uint64_t value : {0ull,1ull,2ull,3ull,4ull,1ull<<32}) {
            load(source);
            who=caller;
            OSNumber argument, input;
            argument.value=value;
            input.value=y700charge.inputGeneration;
            OSDictionary request;
            for (unsigned i=0; i<6; ++i)
                if (mask & (1u<<i)) request.fields[keys[i]]=i==2 ? &input : &argument;
            const auto result=chargeRequest(&request);
            const bool valid=enabled && caller!=CallerPrivilege::None &&
                             ((mask==1 && value<4) || (mask==6 && value==1));
            assert((result==kIOReturnSuccess)==valid && !locked);
            assert(notified==valid && refreshNow==valid && !session.battery.queued);
            assert(y700charge.requested==(valid && mask==6));
            assert(uint64_t(y700charge.mode)==(valid && mask==1 ? value : 0));
            accepted+=valid;
            ++attempts;
        }
    }
    assert(attempts==2304 && accepted==10);
    puts("PASS 2304 request combinations, only four modes and a generation-bound clear accepted");
}

static void exercise() {
    requestMatrix();
    Replay x;
    load(x);
    assert(labels["EldenChargeControlStatus"]=="ready" && ints["EldenFwCtrlClearAllowed"]);
    assert(labels["EldenFirmwareProtectionSource"]=="battmgr-ctrl");
    OSDictionary d;
    OSNumber n;
    n.value=1;
    d.fields["elden-charge-mode"]=&n;
    who=CallerPrivilege::None;
    assert(chargeRequest(&d)==kIOReturnNotPrivileged);
    who=CallerPrivilege::Console;
    d.fields["elden-clear-fw-charge-ctrl"]=&n;
    assert(chargeRequest(&d)==kIOReturnBadArgument);
    d.fields.erase("elden-clear-fw-charge-ctrl");
    d.fields["elden-charge-mode"]=&d;
    assert(chargeRequest(&d)==kIOReturnBadArgument);
    d.fields["elden-charge-mode"]=&n;
    n.value=UINT64_MAX;
    assert(chargeRequest(&d)==kIOReturnBadArgument && !notified);
    n.value=1;
    assert(chargeRequest(&d)==kIOReturnSuccess && notified && refreshNow);
    chargeStep(++clockMs,true,true);
    assert(ints["EldenChargeModeCode"]==1 && ints["EldenChargeDirty"] && !ints["EldenChargeHeld"]);
    assert(pagani_bm_next(&session.battery,x.tx)==24);
    assert(currentChargeWrite(session));
    ++generation;
    assert(!currentChargeWrite(session));
    --generation;
    ++runtime.epoch;
    assert(!currentChargeWrite(session));
    --runtime.epoch;
    chargeNotice(nullptr,nullptr,kIOMessageSystemWillRestart,nullptr,nullptr,0);
    assert(!currentChargeWrite(session) && pdStop && unconfirmed);
    assert(chargeRequest(&d)==kIOReturnNotReady);
    Replay off(false);
    load(off);
    who=CallerPrivilege::Root;
    assert(chargeRequest(&d)==kIOReturnUnsupported);
    load(x);
    d.fields.clear();
    d.fields["elden-clear-fw-charge-ctrl"]=&n;
    assert(chargeRequest(&d)==kIOReturnBadArgument);
    d.fields["elden-clear-input-generation"]=&d;
    assert(chargeRequest(&d)==kIOReturnBadArgument);
    OSNumber version;
    d.fields["elden-clear-input-generation"]=&version;
    version.value=ints["EldenChargeInputGeneration"]+(uint64_t(1)<<32);
    assert(chargeRequest(&d)==kIOReturnNotReady && !y700charge.requested);
    version.value=ints["EldenChargeInputGeneration"];
    d.fields["unexpected"]=&n;
    assert(chargeRequest(&d)==kIOReturnBadArgument);
    d.fields.erase("unexpected");
    assert(ints["EldenChargeInputPort"]==1);
    assert(chargeRequest(&d)==kIOReturnSuccess);
    chargeStep(++clockMs,true,true);
    assert(ints["EldenFwCtrlClearPending"] && !session.battery.queued);
    for(auto &t : session.readAt) if (t) t=clockMs;
    chargeStep(++clockMs,true,false);
    assert(pagani_bm_next(&session.battery,x.tx)==24 && currentChargeWrite(session));
    x.prepareReply();
    assert(erhai_battery_receive(&session.battery,x.rx,24)==PbmSetDone);
    chargeStep(++clockMs,false,false);
    assert(ints["EldenFwCtrlClearPending"] && ints["EldenFwCtrlClearWritesOk"]==1);
    assert(!ints["EldenFwCtrlClearVerified"]);
    session.readAt[PbmChgCtrlEn]=++clockMs;
    session.battery.value[PbmChgCtrlEn]=0;
    chargeStep(clockMs,true,false);
    assert(ints["EldenFwCtrlClearVerified"] && !ints["EldenFwCtrlClearPending"]);
    load(x);
    assert(ints["EldenChargeControlReady"] && ints["EldenFirmwareProtectionHeld"]);
    clockMs+=10001;
    chargeStep(clockMs,false,false);
    assert(!ints["EldenChargeControlReady"] && !ints["EldenFirmwareProtectionHeld"] &&
           !ints["EldenFwCtrlClearAllowed"] && labels["EldenChargeControlStatus"]=="invalid-telemetry");
    clockMs+=60000;
    chargeStep(clockMs,false,false);
    assert(!ints["EldenFirmwareProtectionActive"]);
    assert(!locked);
    puts("PASS worker credential and dispatch checks, serialized GLINK generations, stop timeout and UI readback");
}
} // namespace chargeworker
