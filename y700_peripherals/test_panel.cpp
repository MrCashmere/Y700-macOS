// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <thread>
static std::mutex io;
static bool lid;
static unsigned presses;
extern "C" void *IOLockAlloc() {return &io;}
extern "C" void IOLockFree(void *) {}
extern "C" void IOLockLock(void *p) {static_cast<std::mutex *>(p)->lock();}
extern "C" void IOLockUnlock(void *p) {static_cast<std::mutex *>(p)->unlock();}
extern "C" void y700_touch_lid(int closed) {lid=closed;}
extern "C" unsigned y700_power_epoch(void) {return presses;}
static void IOLog(const char *,...) {}
namespace y700 {
struct I2c {
    enum {ok=0};
    uint8_t regs[128][256]{};
    bool fault=false;
    int writeRead(uint8_t addr,const uint8_t *key,unsigned m,uint8_t *out,unsigned n){
        assert(m==1 && n==1);
        *out=regs[addr][*key];
        return fault;
    }
    int write(uint8_t addr,const uint8_t *in,unsigned n) {
        assert(n==2 && (addr==0x76 || addr==0x2f));
        if(fault)return 1;
        regs[addr][in[0]]=in[1];
        return 0;
    }
};
struct Bus {
    I2c master;
    bool busy=false;
    bool open(unsigned n){assert(!busy && n==8);busy=true;return true;}
};
struct Restore {Bus &b;~Restore(){b.busy=false;}};
}
#include "TestPanel.cpp"
int main(){
    State s[2]{};
    auto &r=bus.master.regs[0x76];
    auto light=[&](){return unsigned(r[4])*256+r[5];};
    assert(!y700_lid_apply(1));
    r[17]=7;r[4]=8;
    assert(y700_bl_probe(nullptr,0,s));
    assert(y700_bl_boot(nullptr,nullptr,500,true,s));
    assert(y700_lid_apply(1) && !light() && lid);
    assert(y700_bl_apply(s,700,true) && !light() && s[0].code==700);
    assert(y700_lid_apply(0) && light()==raw(700) && !lid);
    assert(y700_bl_apply(s,700,false));
    assert(y700_lid_apply(1) && y700_lid_apply(0) && !light());
    assert(y700_bl_apply(s,300,true));
    bus.master.fault=true;
    assert(!y700_lid_apply(1) && !lid && light()==raw(300));
    bus.master.fault=false;
    assert(y700_lid_apply(1));
    ++presses;
    assert(y700_bl_apply(s,301,true) && light()==raw(301) && !lid);
    assert(y700_lid_apply(1));
    bus.master.fault=true;
    assert(!y700_lid_apply(0) && !lid);
    bus.master.fault=false;
    assert(y700_lid_apply(0) && light()==raw(301));
    uint8_t v=0;
    assert(!y700_camera_pmic(0,&v,true) && !y700_camera_pmic(0x10,&v,true));
    std::thread camera([](){
        for(unsigned i=0;i<2000;++i){
            uint8_t val=i;
            assert(y700_camera_pmic(3,&val,true));
            val=0;
            assert(y700_camera_pmic(3,&val,false) && val==uint8_t(i));
        }
    });
    for(unsigned i=0;i<2000;++i) {
        assert(y700_lid_apply(1) && y700_bl_apply(s,i,true) && y700_lid_apply(0));
        assert(light()==raw(i));
    }
    camera.join();
    puts("PASS lid / brightness / manual display off / key override / I2C failure / concurrent camera PMIC");
}
