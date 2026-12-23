// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Run the actual DSP route rendezvous with a synchronous lock and drain model.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include "Route.h"
namespace {
bool held, requested, recording, timeout;
unsigned playbackEpoch, properties, events, resets, waits;
int lock;
enum { kMillisecondScale, THREAD_UNINT, THREAD_TIMED_OUT };
void IOLockLock(int) { assert(!held); held=true; }
void IOLockUnlock(int) { assert(held); held=false; }
void wake() { assert(held); }
void clock_interval_to_deadline(unsigned ms,int,uint64_t *out) { *out=ms; }
int IOLockSleepDeadline(int,bool *drained,uint64_t limit,int) {
    assert(held && !requested && !recording && limit);
    ++waits;
    if(timeout) return THREAD_TIMED_OUT;
    *drained=true;
    return 0;
}
namespace erhai { void invalidateCodec() { assert(held); ++resets; } }
namespace erhaicapture { void requestLocked(bool in) { assert(held); recording=in; } }
struct Service {
    void setProperty(const char *,unsigned,unsigned) { assert(!held); ++properties; }
} mock, *service=&mock;
#include "Worker.inc"
}
int main() {
    routeNotice=[](unsigned j) { assert(!held && (j!=0)==usingHP()); ++events; };
    wantOutput=requested=wantInput=recording=true;
    assert(changeRoute(2,0,0)==2 && !blocked && !waits);
    timeout=true;
    assert(!changeRoute(3,0,0) && !blocked && !resets && requested && recording);
    timeout=false;
    assert(changeRoute(1,0,0) && blocked && !requested && !recording);
    assert(changeRoute(0,1,y700audio::Mic1) && !blocked && requested && recording);
    assert(events==1 && properties==2 && usingHP());
    assert(changeRoute(3,0,0) && resets==1);
    assert(changeRoute(0,1,y700audio::Mic1) && requested && recording && events==1);
    wantOutput=wantInput=requested=recording=false;
    assert(changeRoute(2,0,0) && blocked);
    assert(changeRoute(0,1,y700audio::Mic1) && !blocked && events==1);
    assert(changeRoute(2,0,0));
    wantOutput=true;
    assert(changeRoute(0,0,0) && requested && !recording && !usingHP());
    assert(!held && !blocked && events==2 && properties==4);
    (void)hpRamp;
    puts("PASS DSP drain, busy and timeout, wake reset, unchanged HAL source and queued playback");
}
