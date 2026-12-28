// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Exact generated FC accept/release/deadline methods; only HID transport is a fixture.
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include "StylusHid.h"
#include "FcPenRange.h"
#include "ErhaiTouchWake.h"
using namespace erhaitouch::stylus;
struct Fixture {
    NtPen penCodec{};
    FcPenRange penRange{};
    PatRotation rotation{};
    uint32_t penAngle=0;
    uint8_t penReport[10]={1};
    uint64_t penFrames=0;
    uint32_t penReleases=0,penIdFrames=0,penBadChecksums=0,reports=0;
    uint8_t delivered[10]={};
#include "actual-pen-members.inc"
    void sendPen(){++reports;memcpy(delivered,penReport,sizeof(delivered));}
};
static void sample(uint8_t *f,uint8_t id=1,bool hover=false){
    memset(f,0,120);uint8_t *p=f+65;
    p[0]=id;p[1]=0x42;p[2]=0x40;p[3]=0x2e;p[4]=0xe0;
    if(hover)p[10]=1;else p[5]=0x40;
    p[7]=uint8_t(-30);p[8]=45;p[11]=3;
    for(unsigned i=0;i<13;++i)p[13]-=p[i];
}
int main(){
    unsigned checks=0;
    for(uint32_t delay=0;delay<=101;++delay)for(unsigned angle=0;angle<360;angle+=90)
      for(bool hover:{false,true}){
        Fixture p;uint8_t f[120];sample(f,1,hover);p.rotation.requested=angle;
        p.acceptPenFrame(f,120,500);
        PenSample decoded;assert(decodePenReport(p.delivered,10,decoded));
        assert(p.penFrames==1&&p.reports==1&&p.penRange.near);
        assert(decoded.axes.flags&kInRange);
        assert(bool(decoded.axes.flags&kTip)==!hover);
        const uint32_t wait=p.settlePenDeadline(500+delay,erhaitouch::kActiveIdleWaitMs);
        if(delay<100){assert(wait==100-delay&&p.reports==1&&p.penRange.near);}
        else {
            assert(wait==erhaitouch::kActiveIdleWaitMs&&p.reports==2&&!p.penRange.near&&p.penReleases==1);
            assert(!p.delivered[1]&&!p.delivered[6]&&!p.delivered[7]&&!p.delivered[8]&&!p.delivered[9]);
            assert(p.settlePenDeadline(3000,42)==42&&p.reports==2);
        }
        ++checks;
    }
    Fixture p;uint8_t f[120]; sample(f);p.acceptPenFrame(f,120,1000);
    // A pen ID, unknown frame, corrupt sample and short frame cannot renew a lease.
    for(uint8_t id:{uint8_t(0xf0),uint8_t(0),uint8_t(0xab)}) {
        sample(f,id);p.acceptPenFrame(f,120,1099);
    }
    sample(f);++f[67];p.acceptPenFrame(f,120,1099);
    p.acceptPenFrame(f,119,1099);
    assert(p.penIdFrames==1&&p.penBadChecksums==1&&p.penRange.lastMs==1000);
    assert(p.settlePenDeadline(1099,20)==1);
    p.settlePenDeadline(1100,20);assert(p.penReleases==1&&p.reports==2);
    // Valid held frames renew the 100ms deadline; explicit lift clears immediately.
    sample(f);p.acceptPenFrame(f,120,1200);p.acceptPenFrame(f,120,1299);
    assert(p.settlePenDeadline(1300,20)==20&&p.penRange.near);
    sample(f,0xff);p.acceptPenFrame(f,120,1300);
    assert(p.penReleases==2&&!p.penRange.near);
    const unsigned reports=p.reports; p.settlePenDeadline(2000,20);assert(p.reports==reports);
    sample(f);p.acceptPenFrame(f,120,2001);assert(p.releasePen()); // existing sleep/scan/recovery/stop path
    assert(p.settlePenDeadline(8000,60000)==60000&&!p.penRange.near);
    sample(f);p.acceptPenFrame(f,120,UINT64_MAX-1);
    assert(p.settlePenDeadline(5,60000)==100&&p.penRange.near);
    assert(p.settlePenDeadline(104,60000)==1);
    assert(p.settlePenDeadline(105,60000)==60000&&!p.penRange.near);
    printf("FC actual pen report/lease: %u angle/hover/deadline cases; invalid/ID frames, renewal, explicit lift, sleep, clock retreat PASS\n",checks);
}
