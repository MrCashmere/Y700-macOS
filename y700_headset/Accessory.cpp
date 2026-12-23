// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "Route.h"
#include "../y700_dual/Se5.h"
// Owned by the UCSI producer in ErhaiPower. Keep storage in the earlier
// ErhaiAdsp module so reading the grant never requires a reverse dependency.
extern "C" {
unsigned y700_audio_mask=0;
unsigned y700_audio_epoch[2]{};
}
namespace {
struct Link : y700::Se5Device {
    unsigned grant[2]{};
    unsigned observed[8]{};
    unsigned seen=0, function=0xff, jack=0xff;
    bool configured=false, frozen=false;
    void resetTrace() {
        seen=0;
        function=jack=0xff;
        configured=frozen=false;
        fault=nullptr;
        failedReg=0;
        for (auto &v:observed) v=0xff;
    }
    void beginGrant(unsigned port) {
        grant[port-1]=__atomic_load_n(&y700_audio_epoch[port-1],__ATOMIC_ACQUIRE);
    }
    bool allowed(unsigned port) const {
        // An unplug/replug during DSP drain may leave the mask unchanged.
        return (__atomic_load_n(&y700_audio_mask,__ATOMIC_ACQUIRE)&(1u<<port)) &&
               grant[port-1]==__atomic_load_n(&y700_audio_epoch[port-1],__ATOMIC_ACQUIRE);
    }
    void traceDio(unsigned port,int result) const {
        if (observed[0]==0xf1)
            IOLog("Y700 DIO4480 port %u result %d func=%02x jack=%02x pins=%02x/%02x\n",
                  port,result,function,jack,observed[6],observed[7]);
    }
    bool read(uint8_t reg,uint8_t &v) {
        y700::Se5Guard guard;
        if (!readReg(guard,reg,v)) return false;
        if (reg<8 && !fault && !frozen) { observed[reg]=v; seen|=1u<<reg; }
        if (reg==0x12 && !fault && !frozen) function=v;
        if (reg==0x17 && !fault && !frozen) jack=v;
        return true;
    }
    bool write(uint8_t reg,uint8_t val) {
        // Preserve failed AUX/jack state across the USB rollback.
        if (configured && ((reg==4 && val==0x80) || reg==0x1e)) frozen=true;
        if (reg==4 && val==0xf8) configured=true;
        if (reg==0x12 && val==0x0d) configured=true;
        y700::Se5Guard guard;
        return writeReg(guard,reg,val);
    }
    void delay(unsigned us) { IODelay(us); }
    void sleep(unsigned ms) { IOSleep(ms); }
};
Link link;
y700audio::Route<Link> route;
Y700AudioChange change;
unsigned active;
}
extern "C" void y700_audio_register(Y700AudioChange fn) {
    __atomic_store_n(&change,fn,__ATOMIC_RELEASE);
}
extern "C" int y700_accessory_switch(unsigned port,unsigned mode) {
    if (__atomic_exchange_n(&active,1u,__ATOMIC_ACQUIRE)) return 0;
    link.address=port==1 ? 0x43 : 0x42;
    link.resetTrace();
    if (mode==y700audio::Analog && port>=1 && port<=2 && route.owner!=port) link.beginGrant(port);
    int rc=route.apply(link,port,mode,__atomic_load_n(&change,__ATOMIC_ACQUIRE));
    link.traceDio(port,rc);
    IOLog("Y700 FSA4480 port %u mode %u result %d audio owner %u\n",port,mode,rc,route.owner);
    if (mode>=2 || !rc) {
        const auto *r=link.observed;
        IOLog("Y700 FSA4480 addr=%02x SE5=%s failed-reg=%02x seen=%02x id=%02x cfg=%02x/%02x status=%02x/%02x\n",
              link.address,link.fault?link.fault:"ok",link.fault?link.failedReg:0,
              link.seen,r[0],r[4],r[5],r[6],r[7]);
    }
    __atomic_store_n(&active,0u,__ATOMIC_RELEASE);
    return rc;
}
extern "C" int y700_accessory_poll(unsigned port,unsigned resume) {
    if (__atomic_exchange_n(&active,1u,__ATOMIC_ACQUIRE)) return 1;
    link.address=port==1 ? 0x43 : 0x42;
    link.resetTrace();
    auto old=route.jackState;
    int rc=route.poll(link,port,resume,__atomic_load_n(&change,__ATOMIC_ACQUIRE));
    if (resume || old!=route.jackState || !rc) {
        link.traceDio(port,rc);
        IOLog("Y700 FSA4480 port %u resume %u jack %u result %d\n",port,resume,route.jackState,rc);
    }
    __atomic_store_n(&active,0u,__ATOMIC_RELEASE);
    return rc;
}
