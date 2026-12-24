#include "Y700Route.h"
#include <cassert>
#include <cstdio>
using namespace y700;
int main(){
    Route r;
    Sm8750UsbcObservation o{};
    o.version=o.owned=o.ready=o.valid=o.generation=o.seq=o.connector=1;
    o.updated_ms=10; o.expires_ms=200; o.status_bytes=9; o.ucsi_version=0x120;
    o.status[2]=0x3d; o.status[3]=0x40;
    Session s{};
    sm8750ucsi::PortNotification n{};
    n.ok=n.full=true; n.mux=sm8750ucsi::kMuxUsb3;
    assert(r.status(o,12,1));
    assert(!r.session(s,13,1,true,true,1)); // no port event
    assert(!r.event(n,r.epoch,1,14));
    assert(r.event(n,r.epoch,0,15));
    assert(!r.session(s,16,1,true,true,2)); // witnesses disagree
    assert(r.session(s,16,1,true,true,1));
    assert(!r.session(s,16,2,true,true,1));
    n.full=false;
    assert(!r.event(n,r.epoch,0,16) && !r.session(s,17,1,true,true,1));
    n.full=true;
    assert(!r.session(s,201,1,true,true,1));
    auto old=r.epoch;
    o.status[2]=0;
    assert(!r.status(o,19,1));
    o.status[2]=0x2d;
    o.seq++;
    assert(r.status(o,20,1));
    assert(!r.event(n,old,0,21));
    n.orientation=1;
    assert(r.event(n,r.epoch,0,21));
    assert(r.session(s,22,1,true,true,2));
    n.mux=sm8750ucsi::kMuxUsb3Dp;
    assert(!r.event(n,r.epoch,0,23) && !r.session(s,24,1,true,true,2));
    o.status[3]=0x20;
    assert(!r.status(o,25,1)); // the Mac as DFP
    o.status[3]=0x40; o.status[2]=0x0b;
    assert(!r.status(o,26,1)); // PD only, no data
    o.status[2]=0x3d; o.connector=2;
    assert(!r.status(o,27,2));
    o.connector=1; o.seq=8; o.updated_ms=30;
    n.mux=sm8750ucsi::kMuxUsb3;
    uint32_t presence=2;
    assert(r.status(o,31,1,&presence) && r.event(n,r.epoch,0,32));
    const auto attached=r.epoch;
    assert(r.status(o,33,1,&presence) && r.epoch==attached);
    presence+=4; // Replug between UCSI polls, even with a matching partner.
    assert(!r.status(o,34,1,&presence) && !r.session(s,34,1,true,true,2));
    ++o.seq; o.updated_ms=35;
    assert(r.status(o,36,1,&presence) && r.epoch!=attached);
    assert(!r.event(n,attached,0,37) && !r.session(s,37,1,true,true,2));
    assert(r.event(n,r.epoch,0,38) && r.session(s,39,1,true,true,2));
    n.orientation=0;
    assert(!r.event(n,r.epoch,0,40) && !r.session(s,40,1,true,true,1));
    assert(!r.status(o,41,1,&presence));
    --o.seq; assert(!r.status(o,42,1,&presence));
    o.seq=10; o.updated_ms=43;
    assert(r.status(o,44,1,&presence) && r.event(n,r.epoch,0,45));
    n.port=1; n.svid=0xff01;
    assert(!r.event(n,r.epoch,0,46) && !r.session(s,46,1,true,true,1));
    std::puts("Y700 route: no SS on charger, short edge, stale or conflicting lane data");
}
