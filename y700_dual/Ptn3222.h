// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "Se5.h"

namespace y700 {
// TB322FC SKU2 DTBO 51, fragments 32 and 34: SE5/0x4f is the M31
// repeater. Both connector tables have the same four value/register
// pairs. The NXP version register is 0x13 (hq_ptn3222_repeater.ko);
// the tablet's original probe log identifies revision 0xa2.
// Never drive the PMIC reset GPIO or assume an ID from an address ACK.
struct Ptn3222 {
    static constexpr uint8_t address=0x4f, version=0x13, expected=0xa2;
    static constexpr uint8_t reg[]={0x06,0x07,0x08,0x0a};
    static constexpr uint8_t tune[]={0x40,0x22,0x65,0x03};
    enum Result { ready, restored, idle, busy, noId, unknownId, snapshot,
                  program, verify, restorePending };
    unsigned dirty=0;
    uint8_t saved[4]{};
    uint8_t id=0, failedReg=0;

    template<class IO> bool identify(IO &io, const Se5Guard &guard) {
        id=0;
        return io.readReg(guard,version,id) && id==expected;
    }

    // A NACK may arrive after a write took effect. Check every attempted
    // register, in reverse order. Keep unconfirmed restores for reclaim.
    template<class IO> bool rollback(IO &io, const Se5Guard &guard) {
        if (!dirty) return true;
        if (!identify(io,guard)) return false;
        for (int i=3;i>=0;--i) {
            if (!(dirty&(1u<<i))) continue;
            uint8_t now;
            if (!io.readReg(guard,reg[i],now)) continue;
            if (now!=saved[i]) {
                // A different value since the loan could be a firmware change.
                if (now!=tune[i] || !io.writeReg(guard,reg[i],saved[i]) ||
                    !io.readReg(guard,reg[i],now) || now!=saved[i]) continue;
            }
            dirty &= ~(1u<<i);
        }
        return !dirty;
    }

    // Only the DWC3 worker calls this, with endpoints halted and before
    // publishing the release, or after the host returned the controller.
    template<class IO> Result switchMode(IO &io, bool host) {
        failedReg=0;
        if (!host && !dirty) return idle;
        Se5Guard guard;
        if (!guard.held) return busy;
        io.address=address;
        if (!rollback(io,guard)) return restorePending;
        if (!host) return restored;
        id=0;
        if (!io.readReg(guard,version,id)) return noId;
        if (id!=expected) return unknownId;
        for (unsigned i=0;i<4;++i) {
            if (!io.readReg(guard,reg[i],saved[i])) {
                failedReg=reg[i];
                return snapshot;
            }
        }
        for (unsigned i=0;i<4;++i) {
            if (saved[i]==tune[i]) continue;
            dirty |= 1u<<i;
            uint8_t got;
            bool wrote=io.writeReg(guard,reg[i],tune[i]);
            if (!wrote || !io.readReg(guard,reg[i],got) || got!=tune[i]) {
                failedReg=reg[i];
                rollback(io,guard);
                return wrote ? verify : program;
            }
        }
        return ready;
    }
};
}
