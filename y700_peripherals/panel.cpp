// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "Lock.hpp"
#define y700_bl_probe probeBase
#define y700_bl_boot bootBase
#define y700_bl_apply applyBase
#include "../y700_av/backlight.cpp"
#undef y700_bl_probe
#undef y700_bl_boot
#undef y700_bl_apply

namespace {
void *shared;
bool closed, known;
unsigned desired, lastPress;
}
extern "C" unsigned y700_power_epoch(void);
extern "C" void y700_touch_lid(int);
extern "C" bool y700_bl_probe(void *arg,unsigned n,State *s) {
    Guard g(shared);
    if(!g.lock || !probeBase(arg,n,s))return false;
    desired=s[0].code;
    known=true;
    return true;
}
extern "C" bool y700_bl_boot(void *a,void *b,unsigned code,bool on,State *s) {
    Guard g(shared);
    if(!g.lock || code>2047)return false;
    bool ok=bootBase(a,b,code,on,s);
    desired=on?code:0;
    known=true;
    return ok;
}
extern "C" bool y700_bl_apply(State *s,unsigned code,bool on) {
    Guard g(shared);
    if(!g.lock)return false;
    // A physical key also recovers the panel if the SSC guard has halted.
    if(closed && lastPress!=y700_power_epoch()){
        closed=false;
        y700_touch_lid(0);
    }
    if(!applyBase(s,code,on && !closed))return false;
    desired=on?code:0;
    known=true;
    // Keep the logical brightness unchanged when the cover masks the lamp.
    if(closed)record(s,desired);
    return true;
}
extern "C" int y700_lid_apply(int close) {
    Guard g(shared);
    if(!g.lock)return 0;
    if(closed==bool(close))return 1;
    if(!known)return 0;
    if(close)lastPress=y700_power_epoch();
    State result[2]={};
    bool ok=applyBase(result,desired,!close && desired);
    // Always release touch on open, even if the lamp needs a retry.
    if(!close || ok)y700_touch_lid(close);
    if(ok){
        closed=close;
        IOLog("Y700 Hall: cover=%d brightness=%u\n",close,desired);
    }
    return ok;
}

// Camera LDO and backlight share GPIO8/9. Do not hold this mutex over
// camera PLL settling delays or frame capture.
extern "C" bool y700_camera_pmic(uint8_t reg,uint8_t *value,bool write) {
    if(!value || !((reg==0 && !write) || (reg>=3 && reg<=7) || reg==9 || reg==14))return false;
    Guard g(shared);
    if(!g.lock)return false;
    Restore done{bus};
    if(!bus.open(8))return false;
    if(!write)return bus.master.writeRead(0x2f,&reg,1,value,1)==I2c::ok;
    const uint8_t data[]={reg,*value};
    return bus.master.write(0x2f,data,2)==I2c::ok;
}
