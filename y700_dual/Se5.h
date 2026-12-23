// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <stdint.h>

// Sm8750Dwc3 is linked before ErhaiAdsp. The two board drivers serialize
// access locally; this is not a lock on the remote processor using GENI.
extern "C" unsigned y700_se5_active;
extern "C" void IOSleep(unsigned);
namespace y700 {
struct Se5Guard {
    bool held = false;
    explicit Se5Guard(unsigned waitMs=20) {
        for (;;) {
            unsigned free = 0;
            if (__atomic_compare_exchange_n(&y700_se5_active,&free,1u,false,
                                            __ATOMIC_ACQUIRE,__ATOMIC_RELAXED)) {
                held = true;
                break;
            }
            if (!waitMs) break;
            --waitMs;
            IOSleep(1);
        }
    }
    ~Se5Guard() { if (held) __atomic_store_n(&y700_se5_active,0u,__ATOMIC_RELEASE); }
    Se5Guard(const Se5Guard &) = delete;
    Se5Guard &operator=(const Se5Guard &) = delete;
};
}

#ifndef Y700_SE5_MODEL
#include "../y700_av/bus.hpp"
namespace y700 {
struct Se5Device {
    Bus bus{};
    uint8_t address = 0;
    volatile uint32_t *se5 = nullptr;
    const char *fault = nullptr;
    uint8_t failedReg = 0;
    bool fail(const char *what) {
        if (!fault) fault=what;
        return false;
    }

    // Every transfer restores pinmux and the output latches. Refuse a busy
    // GENI master/secondary, island-owned lines, or a line already held low.
    bool begin(const Se5Guard &guard) {
        if (!guard.held) return fail("se5-lock");
        if (!se5) se5 = reinterpret_cast<volatile uint32_t *>(ml_io_map(0xa94000,0x4000));
        if (!se5) return fail("se5-map");
        if ((se5[0x40/4]&0x1001)) return fail("se5-busy");
        if (!bus.open(52)) return fail("pins-unavailable");
        if ((se5[0x40/4]&0x1001) || !(bus.data.p[1]&bus.clock.p[1]&1)) {
            bus.close();
            return fail("bus-changed");
        }
        return true;
    }
    bool readReg(const Se5Guard &guard, uint8_t reg, uint8_t &v) {
        if (!fault) failedReg=reg;
        if (!begin(guard)) return false;
        Restore restore{bus};
        const auto r=bus.master.writeRead(address,&reg,1,&v,1);
        return r==sm8750i2c::I2c::ok || fail(sm8750i2c::i2cName(r));
    }
    bool writeReg(const Se5Guard &guard, uint8_t reg, uint8_t value) {
        if (!fault) failedReg=reg;
        if (!begin(guard)) return false;
        Restore restore{bus};
        const uint8_t bytes[]={reg,value};
        const auto r=bus.master.write(address,bytes,2);
        return r==sm8750i2c::I2c::ok || fail(sm8750i2c::i2cName(r));
    }
};
}
#endif
