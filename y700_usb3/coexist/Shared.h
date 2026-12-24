// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

namespace y700dock {
// One grant per DP activation, including retrains on the same cable. The
// coordinator owns the storage. The DP bridge only receives a const view.
struct Permit {
    uint64_t cable=0, display=0;
    unsigned pin=0,cc=0;
    bool allows(uint64_t ticket,unsigned assignment,unsigned orientation) const {
        return ticket && ticket==display && cable && pin==assignment &&
               (pin==4 || pin==6) && orientation<2 && cc==orientation+1;
    }
};

inline bool byteValue(uint32_t raw,unsigned &value) {
    value=raw&255u;
    return value!=255 && (raw==value || raw==value*0x01010101u);
}
// QMP v8 shared controls are byte registers, even on the 32-bit bus.
template<class Read> bool mixedCom(Read read,unsigned cc) {
    unsigned mode,reset,power,swi,typec,over;
    return (cc==1 || cc==2) &&
           byteValue(read(0),mode) && mode==3 &&
           byteValue(read(4),reset) && !reset &&
           byteValue(read(8),power) && (power&1) &&
           byteValue(read(12),swi) && !swi &&
           byteValue(read(16),typec) && (typec&7)==cc+1 &&
           byteValue(read(28),over) && !over;
}
} // namespace y700dock
