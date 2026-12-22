// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "Sm8750BitI2c.h"
extern "C" uintptr_t ml_io_map(uint64_t,uintptr_t);
extern "C" void IOLog(const char*,...);
extern "C" void IOSleep(unsigned);
extern "C" void IODelay(unsigned);
namespace y700 {
using namespace sm8750i2c;
static inline volatile uint32_t *pin(unsigned n) {
    const uintptr_t phys=0x0f100000u+n*4096u;
    uintptr_t va=ml_io_map(phys&~uintptr_t(16383),16384);
    return va?(volatile uint32_t *)(va+(phys&16383)):nullptr;
}
static inline void store(volatile uint32_t *p,uint32_t v){*p=v; __builtin_arm_dsb(15);}
struct Wire {
    volatile uint32_t *p;
    unsigned ctl,io,released;
    bool setup(volatile uint32_t *v,bool apps){
        p=v;
        if(!p)return false;
        ctl=p[0];io=p[1]&2;
        if((ctl&0x1800)==0x800 && !apps)return false;
        released=(ctl&~0x3ffu)|3u|((apps && (ctl&0x800))?0x1000u:0);
        return true;
    }
    void line(bool high){store(p,high?released:released|0x200);}
    void start(){line(true);store(p+1,0);}
    void end(){line(true);store(p+1,io);store(p,ctl);}
};
struct Bus {
    Wire data,clock;
    BitI2c master;
    bool busy;
    bool open(unsigned n){
        if(!data.p){
            auto *v=pin(n);
            if(!v)return false;
            data.p=v;clock.p=v+1024;
        }
        // live.dts:3556-3589 explicitly assigns SE9 GPIO4/5 to APPS.
        if(!data.setup(data.p,n==4)||!clock.setup(clock.p,n==4))return false;
        if(!(data.p[1]&clock.p[1]&1))return false;
        data.start();clock.start();busy=true;
        master.configure({this,[](void *b,bool v){((Bus*)b)->data.line(v);},
            [](void *b,bool v){((Bus*)b)->clock.line(v);},
            [](void *b){return bool(((Bus*)b)->data.p[1]&1);},
            [](void *b){return bool(((Bus*)b)->clock.p[1]&1);},
            [](void*,unsigned t){IODelay(t);}},5,2000);
        IODelay(12);
        return true;
    }
    void close(){if(busy){clock.end();data.end();busy=false;}}
};
struct Restore {Bus &b; ~Restore(){b.close();}};
}
