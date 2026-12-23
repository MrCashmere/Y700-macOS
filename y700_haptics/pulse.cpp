// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Dedicated SE6, no ErhaiKeyboard owner. Run from a sleepable worker only.
#include "bus.hpp"
#include "Aw86937.h"

extern "C" int y700_covered(void);
namespace {
using namespace y700;
static constexpr uint8_t firmware[] = {
#include "wave.inc"
};
static_assert(y700aw::valid(firmware, sizeof(firmware)), "unexpected AW86937 RAM image");
static constexpr unsigned resetPins[2] = {127,119};

struct Transport {
    Bus bus;
    bool allowed() const { return !y700_covered(); }
    volatile uint32_t *rst[2];
    unsigned saved[2], savedIO[2], released;
    void sleep(unsigned ms) { IOSleep(ms); }

    bool wake(unsigned i) {
        if (!rst[i]) rst[i] = pin(resetPins[i]);
        auto p = rst[i];
        if (!p) return false;
        const unsigned cfg = p[0];
        // Never take a line from a peripheral function or a non-APPS owner.
        if ((cfg & 0x3c) || (cfg & 0x1800) == 0x800) return false;
        if (p[1] & 1) return true;
        // The ID register is inaccessible under reset. Only deassert the
        // board-defined active-low reset here; no device writes before ID.
        saved[i] = cfg;
        savedIO[i] = p[1] & 2;
        released |= 1u << i;
        store(p+1, 2);
        store(p, (cfg & ~0x3ffu) | 0x200u);
        sleep(4);
        return (p[1] & 1) != 0;
    }
    void restore(unsigned i) {
        if (!(released & (1u << i))) return;
        auto p = rst[i];
        store(p+1, savedIO[i]);
        store(p, saved[i]);
    }
    // A failed STOP or a stuck device must not leave an active output.
    void reset(unsigned i) {
        auto p = rst[i];
        store(p+1, 0);
        store(p, (p[0] & ~0x3ffu) | 0x200u);
        sleep(2);
    }
    bool read(unsigned i, uint8_t reg, uint8_t *dst, unsigned n) {
        return bus.master.writeRead(uint8_t(0x5a+i), &reg, 1, dst, n) == I2c::ok;
    }
    bool write(unsigned i, uint8_t reg, const uint8_t *data, unsigned n) {
        uint8_t bytes[17];
        if (n > 16) return false;
        bytes[0] = reg;
        for (unsigned j=0; j<n; ++j) bytes[1+j] = data[j];
        return bus.master.write(uint8_t(0x5a+i), bytes, n+1) == I2c::ok;
    }
};

static Transport transport{};
static y700aw::Pair<Transport> pair{transport};
static unsigned active;

static bool run(unsigned mask) {
    if (!transport.allowed() || !transport.bus.open(56)) return false;
    Restore close{transport.bus};
    transport.released = 0;
    bool ok = true;
    for (unsigned i=0; ok && i<2; ++i)
        if (mask & (1u<<i)) ok = transport.wake(i);
    pair.warm &= ~transport.released;
    if (ok) ok = pair.play(mask, firmware, sizeof(firmware));
    if (!ok) {
        for (unsigned i=0; i<2; ++i) transport.restore(i);
        pair.warm &= ~mask;
    }
    return ok;
}
} // namespace

extern "C" int y700_pulse(unsigned mask) {
    if (!mask || mask > 3 || __atomic_exchange_n(&active,1u,__ATOMIC_ACQUIRE)) return 0;
    pair.observed = pair.fault = 0;
    bool ok = run(mask);
    IOLog("Y700 AW86937 mask=%u %s wave=%u observed=%u faults=%04x\n",
          mask, ok ? "ok" : "failed", y700aw::oneShot, pair.observed, pair.fault);
    __atomic_store_n(&active,0u,__ATOMIC_RELEASE);
    return ok ? 1 : 0;
}
