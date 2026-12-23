// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "Pointer.h"
#include "NativeOutput.h"
#include "PanelState.h"
#include <cassert>
#include <cstdio>
using namespace y7;
int main(){
    for (unsigned b=0;b<64;b++)
        assert(repairLockPanel(b&1,b&2,b&4,b&8,b&16,b&32)==(b==15));
    puts("PASS 64 lock keyboard guards, including off, asleep, switch control, already running");
    const auto saved=y7pack({350,462,948,785});
    for(int m=0;m<8;m++){
        assert(panelRequest(saved,panelRunning(1,0,0),m)!=Y7_TAG);
        assert(panelRequest(saved,0,m)==Y7_TAG);
        assert(panelRequest(saved,panelRunning(1,0,1),m)==Y7_TAG);
        assert(panelRequest(saved,panelRunning(1,1,0),m)==Y7_TAG);
        assert(panelRequest(saved,panelRunning(0,0,0),m)==Y7_TAG);
        assert(panelRequest(Y7_TAG,1,m)==Y7_TAG);
    }
    assert(panelRequest(saved,1,8)==Y7_TAG);
    Router router{};
    Finger formerlyOverKey{1,0,600,1120},formerlyOverShadow{2,0,800,2100};
    const Y7Rect open=y7unpack(panelRequest(saved,1,0));
    const Y7Rect closed=y7unpack(panelRequest(saved,0,0));
    assert(intercept(open,formerlyOverKey) && !intercept(open,formerlyOverShadow));
    assert(inside(open,raw(formerlyOverShadow)));
    assert(!inside(open,landscape(raw(formerlyOverShadow))));
    auto down=router.route(&formerlyOverKey,1,open);
    assert(down.start && !down.size);
    assert(router.route(nullptr,0,closed).end);
    Finger both[]={formerlyOverKey,formerlyOverShadow};
    auto direct=router.route(both,2,closed);
    assert(direct.size==2 && !direct.start && !direct.hold);
    router.route(nullptr,0,closed);
    auto reopened=router.route(both,2,open);
    assert(reopened.start && reopened.size==1 && reopened.direct[0].id==formerlyOverShadow.id);
    puts("PASS native keyboard close with stale preferences, hidden, launching, off, two direct contacts and reopen");
    assert(currentMode==legacy && !integrated(Y7_TAG) && !integrated(Y7_PEN_TAG));
    for(unsigned i=0;i<65536;i++)assert(integrated(uint64_t(i)<<48)==(i>=0x5940&&i<0x5960));
    for(unsigned t=0;t<4;t++)for(int m=0;m<8;m++){
        auto value=panelRequestForAngle(saved,1,m,int(90*t));
        assert(integrated(value) && panelTurns(value)==t && ((value>>48)&7)==unsigned(m));
        if(t==3)assert(value==panelRequest(saved,1,m));
    }
    for(unsigned x=0;x<32768;x++) {
        Pos p{uint16_t(x),uint16_t((x*911u)%32768)};
        for(unsigned t=0;t<4;t++){
            auto back=axes(rotated(p,t),0,t);
            assert(back.x==p.x && back.y==p.y);
        }
        auto a=axes(landscape(p),0);
        assert(a.x==p.x&&a.y==p.y);
        auto c=axes(axes(p,0),2);
        assert(c.x==p.x&&c.y==p.y);
    }
    for(unsigned i=0;i<=legacy;i++){
        Pointer ptr{};
        unsigned seq=0,count=0;
        Pos d{1234,5678};
        auto p=i==legacy?d:axes(d,i);
        auto sink=[&](const uint8_t *b,unsigned n) {
            assert(n==6 && b[0]==2 && b[2]+256*b[3]==p.x && b[4]+256*b[5]==p.y);
            seq=seq*10+b[1];++count;return true;
        };
        NativeOutput output{sink,i};
        Batch f{};f.start=f.hold=true;f.at=d;
        ptr.apply(f,output);ptr.release(output);
        assert(!ptr.pressed && seq==(i==legacy?230u:2320u) && count==(i==legacy?3u:4u));
    }
    puts("PASS orientation round trips, board mode decoding and tip-up before proximity exit");
}
