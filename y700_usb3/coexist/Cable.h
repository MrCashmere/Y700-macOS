// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

namespace y700dock {
// One DP worker publishes a D/F connection. One USB worker can pin it.
// Revocation cancels forward progress without stealing the cleanup loan.
// No cross-driver lock is held while either worker is sleeping.
class Cable {
    static constexpr uint64_t held=1, closing=2;
    uint64_t state=0, serial=0;
    uint64_t read() const {return __atomic_load_n(&state,__ATOMIC_ACQUIRE);}
public:
    uint64_t offer(unsigned pin,unsigned cc) {
        if (read() || (pin!=4 && pin!=6) || (cc!=1 && cc!=2)) return 0;
        auto value=(++serial<<8)|(pin<<4)|(cc<<2);
        uint64_t idle=0;
        return __atomic_compare_exchange_n(&state,&idle,value,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)
               ? value : 0;
    }
    uint64_t available() const {
        auto value=read();
        return (value&closing)?0:value&~held;
    }
    bool pin(uint64_t ticket) {
        if (!ticket || (ticket&3)) return false;
        auto expected=ticket;
        return __atomic_compare_exchange_n(&state,&expected,ticket|held,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
    }
    bool unpin(uint64_t ticket) {
        auto value=read();
        while (ticket && (value&~closing)==(ticket|held)) {
            if (__atomic_compare_exchange_n(&state,&value,value&~held,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
                return true;
        }
        return false;
    }
    // Safe on the notification thread, including while offer races a
    // second pin assignment. The scan worker performs all actual teardown.
    void revoke() {__atomic_fetch_or(&state,closing,__ATOMIC_ACQ_REL);}
    bool retire() {
        auto value=__atomic_fetch_or(&state,closing,__ATOMIC_ACQ_REL);
        if (value&held) return false;
        __atomic_store_n(&state,uint64_t(0),__ATOMIC_RELEASE);
        return true;
    }
};
}
extern "C" uint64_t y700_dock_available();
extern "C" bool y700_dock_pin(uint64_t ticket);
extern "C" bool y700_dock_unpin(uint64_t ticket);
