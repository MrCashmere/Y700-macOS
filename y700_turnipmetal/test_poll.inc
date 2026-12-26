// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Host interfaces for the unmodified service methods in Poll.inc.
#include <cerrno>
#include <mutex>
#include "Governor.h"

static volatile int32_t sm8750_thermal_state = -1;
static uint64_t uptime = 99;
uint64_t nowUs(void *) { return uptime*1000; }
struct Request { bool newptr; int value, error = 0; };
struct sysctl_oid { const char *name; int *value; int flags; };
enum { CTLTYPE_INT=1, CTLFLAG_RW=2, CTLFLAG_LOCKED=4 };
#define SYSCTL_HANDLER_ARGS (sysctl_oid *oidp, void *arg1, Request *req)
#define SYSCTL_NODE_MANUAL(parent,id,name,flags,fn,desc) sysctl_oid sysctl_##parent##_##name{#name,nullptr,flags}
#define SYSCTL_OID_MANUAL(parent,id,name,flags,p,unused,fn,fmt,desc) sysctl_oid sysctl_##parent##_##name{#name,p,flags}
int sysctl_handle_int(sysctl_oid *o, int *value, int, Request *req) {
    assert(o->flags == (CTLTYPE_INT|CTLFLAG_RW|CTLFLAG_LOCKED));
    if (req->newptr) *value = req->value;
    else req->value = *value;
    return req->error;
}
struct {
    unsigned fastSwitchReady=1, inputBoosts=0;
    std::mutex *fcLock[2]{};
    governor::SchedutilDomain sched[2]{};
} schedState;
struct FcGuard {
    std::lock_guard<std::mutex> held;
    explicit FcGuard(std::mutex *l) : held(*l) {}
};
void nanoseconds_to_absolutetime(uint64_t ns, uint64_t *ticks) { *ticks=ns*24/1000; }
#include "Controls.inc"

enum { kIOPMCPUPowerLimitProcessorSpeedKey, kIOPMCPUPowerLimitProcessorCountKey,
       kIOPMCPUPowerLimitSchedulerTimeKey, kIOReturnSuccess, kIOMessageServicePropertyChange };
struct OSNumber {
    uint32_t n;
    static OSNumber *withNumber(uint64_t n,unsigned bits) {
        assert(bits==32); return new OSNumber{uint32_t(n)};
    }
};
struct OSDictionary {
    uint32_t value[3]{};
    static OSDictionary *withCapacity(unsigned n) { assert(n==3); return new OSDictionary; }
    void setObject(int key,OSNumber *v) { assert(unsigned(key)<3); value[key]=v->n; }
};
struct IOPMrootDomain {
    unsigned speed=0, warning=0;
    int systemPowerEventOccurred(int sym,unsigned value) {
        assert(sym==1); warning=value; return kIOReturnSuccess;
    }
    int systemPowerEventOccurred(int sym,OSDictionary *limits) {
        assert(sym==2 && limits->value[1]==8 && limits->value[2]==100);
        speed=limits->value[0]; return kIOReturnSuccess;
    }
};
#define OSSafeReleaseNULL(p) do { delete (p); (p)=nullptr; } while (false)
static bool rejectGpu;
static unsigned requestedGpu, parkedGpu;
bool gpuCeiling(unsigned limit) { requestedGpu=limit; return !rejectGpu; }
void adreno830_dcvs_park_if_above(unsigned limit) { parkedGpu=limit; }
unsigned erhai_gpu_levels_khz(uint32_t *levels,unsigned count) {
    assert(count>=10);
    for (unsigned i=0; i<10; ++i) levels[i]=100*(i+1);
    return 10;
}
