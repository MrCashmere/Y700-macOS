// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Exercise the original arbitration and hot-unplug epochs. Only model the
// sleeping lock and the physical FSA hardware.
#define PORT_MODEL
#include "../../y700_peripherals/ports.cpp"
#include <cassert>

unsigned auxMode[2]{};
extern "C" void *IOLockAlloc() {static int m; return &m;}
extern "C" void IOLockFree(void *) {}
extern "C" void IOLockLock(void *) {}
extern "C" void IOLockUnlock(void *) {}
extern "C" int y700_accessory_switch(unsigned port,unsigned mode) {
    assert(port>=1 && port<=2 && mode<=3 && (!mode || !auxMode[port-1]));
    auxMode[port-1]=mode;
    return 1;
}
extern "C" int y700_accessory_poll(unsigned port,unsigned) {
    assert(port>=1 && port<=2 && auxMode[port-1]==1);
    return 1;
}
