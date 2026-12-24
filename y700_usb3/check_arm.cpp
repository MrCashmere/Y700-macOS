// SPDX-License-Identifier: BSD-2-Clause-Patent
// Compile-only. Instantiate the full host entry and return paths against the
// board integration contract. Never link a host test double into a device KC.
#include "Y700Gen2.h"
namespace y700 {
struct Backend {
    // KernelHal
    uint32_t rd(uint64_t);
    void wr(uint64_t,uint32_t);
    bool glueClocked();
    void delayUs(unsigned);
    void sleepMs(unsigned);
};
template class Standalone<Backend>;
bool update(Route &r,const Sm8750UsbcObservation &o,uint64_t now,unsigned selected,const uint32_t *presence) {
    return r.status(o,now,selected,presence);
}
bool notify(Route &r,const sm8750ucsi::PortNotification &n,uint64_t epoch,unsigned mapped,uint64_t now) {
    return r.event(n,epoch,mapped,now);
}
}
