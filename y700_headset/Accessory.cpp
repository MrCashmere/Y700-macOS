// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "Route.h"
#include "../y700_av/bus.hpp"
// Owned by the UCSI producer in ErhaiPower. Keep storage in the earlier
// ErhaiAdsp module so reading the grant never requires a reverse dependency.
extern "C" { unsigned y700_audio_mask=0; }
namespace {
struct Link {
    y700::Bus bus{};
    uint8_t address;
    volatile uint32_t *se5;
    bool allowed(unsigned port) const {
        return (__atomic_load_n(&y700_audio_mask,__ATOMIC_ACQUIRE)&(1u<<port))!=0;
    }
    bool ready() {
        if (!se5) se5=reinterpret_cast<volatile uint32_t *>(ml_io_map(0xa94000,0x4000));
        // GENI_STATUS: don't touch active master or secondary sequencers.
        return se5 && !(se5[0x40/4]&0x1001) && bus.open(52);
    }
    bool read(uint8_t reg,uint8_t &v) {
        if (!ready()) return false;
        y700::Restore restore{bus};
        return bus.master.writeRead(address,&reg,1,&v,1)==sm8750i2c::I2c::ok;
    }
    bool write(uint8_t reg,uint8_t val) {
        if (!ready()) return false;
        y700::Restore restore{bus};
        uint8_t b[]={reg,val};
        return bus.master.write(address,b,2)==sm8750i2c::I2c::ok;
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
    int rc=route.apply(link,port,mode,__atomic_load_n(&change,__ATOMIC_ACQUIRE));
    IOLog("Y700 FSA4480 port %u mode %u result %d audio owner %u\n",port,mode,rc,route.owner);
    __atomic_store_n(&active,0u,__ATOMIC_RELEASE);
    return rc;
}
extern "C" int y700_accessory_poll(unsigned port,unsigned resume) {
    if (__atomic_exchange_n(&active,1u,__ATOMIC_ACQUIRE)) return 1;
    link.address=port==1 ? 0x43 : 0x42;
    auto old=route.jackState;
    int rc=route.poll(link,port,resume,__atomic_load_n(&change,__ATOMIC_ACQUIRE));
    if (resume || old!=route.jackState || !rc)
        IOLog("Y700 FSA4480 port %u resume %u jack %u result %d\n",port,resume,route.jackState,rc);
    __atomic_store_n(&active,0u,__ATOMIC_RELEASE);
    return rc;
}
