// SPDX-License-Identifier: GPL-2.0-only
// Board adaptation. Register sequences and timing references in NOTICE.md.
#pragma once
#include "EldenTables.h"
#include <stddef.h>

namespace erhaicamera {
enum class Sensor { rear, front };
enum class Rail { phyRear, phyFront, phyPll };
struct BoardSensor {
    unsigned address, mclk, mclkHz, phy, linkHz, lanes;
    unsigned sda, scl, reset;
};
struct Mode { unsigned width, height, hts, vts, pixelRate; };
constexpr Mode mode(Sensor s, bool) {
    return s == Sensor::rear ? Mode{4080,3072,5840,3184,558933333}
                             : Mode{3264,2448,3652,2548,281600000};
}
constexpr unsigned chipId(Sensor s) { return s == Sensor::rear ? 0x38ee : 0x08a8; }
constexpr unsigned phyTimerRcg(unsigned phy) { return 0x10004 + 0x20 * phy; }
constexpr unsigned phyTimerBranch(unsigned phy) { return phyTimerRcg(phy) + 0x18; }
constexpr unsigned phyBranch(unsigned phy) { return phyTimerRcg(phy) + 0x1c; }

// The backlight module owns I2C10. Its exported transfer is serialized with
// AW99706A operations. Only the camera session owns the WL2868C enable pins.
// Never adopt an enabled LDO or overwrite selectors before matching chip ID.
template<class Ops> class EldenSensor {
    Ops &io;
    const BoardSensor &board;
    bool rear;
    bool pmicOwned = false, resetOwned = false, clock = false, powered = false;
    bool configured = false, streaming = false, lens = false;
    uint8_t initial = 0, enabled = 0;
    struct Change { uint8_t ldo, old; } changes[4]{};
    unsigned count = 0;
    bool write(uint16_t reg, unsigned bytes, unsigned data) {
        return io.write(board.address, reg, bytes, data);
    }
    template<size_t N> bool table(const Register (&entries)[N]) {
        for (const auto &r : entries)
            if (!write(r.address, rear ? 2 : 1, r.value)) return false;
        return true;
    }
    bool checked(uint8_t reg, uint8_t value) {
        uint8_t after = 0;
        return io.pmic(reg, value, true) && io.pmic(reg, after, false) && value == after;
    }
    bool enable(uint8_t n, unsigned mv) {
        const unsigned base = n <= 2 ? 496 : 1504;
        if (!n || n > 7 || n == 6 || count == 4 || mv < base || (mv - base) % 8) return false;
        const unsigned sel = (mv - base) / 8;
        const uint8_t mask = n <= 2 ? 0x7f : 0xff;
        uint8_t old = 0;
        if (sel > mask || !io.pmic(2 + n, old, false)) return false;
        changes[count++] = {n, old};
        if (!checked(2 + n, uint8_t((old & ~mask) | sel))) return false;
        enabled |= uint8_t(1u << (n - 1));
        if (!checked(0x0e, uint8_t(0x80 | enabled))) return false;
        io.delay(1000);
        return true;
    }
    bool startLens() {
        if (!enable(5, 2808)) return false;
        io.delay(10000);
        constexpr uint8_t sequence[][2] = {{2,2},{3,2},{4,0},{6,0x40},{7,0x7c}};
        for (const auto &pair : sequence) {
            if (!io.vcm(pair[0], pair[1], false)) {
                // Only a missing address on the very first transaction
                // permits fixed-focus capture. Never ignore a data NACK,
                // a bus error, partial setup or a failed LDO readback.
                if (&pair != sequence || !io.lensAbsent()) return false;
                const Change &supply = changes[count-1];
                enabled &= uint8_t(~(1u << 4));
                if (supply.ldo != 5 || !checked(0x0e, uint8_t(0x80 | enabled))) return false;
                io.delay(1000);
                if (!checked(7, supply.old)) return false;
                --count;
                io.delay(100000);
                return true;
            }
            io.delay(100);
        }
        io.delay(7000);
        lens = true;
        return true;
    }
public:
    EldenSensor(Ops &ops, const BoardSensor &b, Sensor s): io(ops), board(b), rear(s == Sensor::rear) {}
    // The single session owner always calls powerOff(), including a failed
    // powerOn(). No physical-off claim is made on failed readback.
    bool powerOn() {
        if (pmicOwned || resetOwned || count || clock || powered) return false;
        if (!io.vote(rear ? Rail::phyRear : Rail::phyFront) || !io.vote(Rail::phyPll)) return false;
        resetOwned = true;
        if (!io.reset(false)) return false;
        pmicOwned = true;
        if (!io.chipEnable(true)) return false;
        io.delay(1000);
        uint8_t id = 0;
        if (!io.pmic(0, id, false) || id != 0x82 || !io.pmic(0x0e, initial, false) || (initial & 0x7f))
            return false;
        if (!enable(7, 1800) || !enable(rear ? 1 : 2, rear ? 1128 : 1288) ||
            !enable(rear ? 4 : 3, rear ? 2824 : 2816)) return false;
        if (rear) {
            if (!io.reset(true)) return false;
            io.delay(1000);
        }
        clock = true;
        if (!io.mclk(true)) return false;
        if (!rear) {
            io.delay(10000);
            if (!io.reset(true)) return false;
        }
        io.delay(rear ? 15000 : 3000);
        uint32_t chip = 0;
        if (!io.read(board.address, rear ? 0x0000 : 0x03f0, 2, chip) ||
            chip != chipId(rear ? Sensor::rear : Sensor::front)) return false;
        powered = true;
        return true;
    }
    bool focus(unsigned position) {
        if (!lens || position > 1023 || !io.vcm(3, position, true)) return false;
        // Live focus sampling skips the next completed frame for settling.
        return true;
    }
    bool hasLens() const { return lens; }
    bool controls(unsigned exposure, unsigned gain) {
        if (!powered || exposure < (rear ? 2u : 4u) || exposure > (rear ? 3174u : 2532u) ||
            gain < 1024 || gain > 16384) return false;
        // ABI gain is in units of 1/1024. S5KJNS uses steps of 1/32.
        const unsigned raw = rear ? (gain + 16) / 32 : gain;
        if (rear && !write(0x6028,2,0x4000)) return false;
        bool ok = write(0x0104,1,1) && write(0x0202,1,exposure >> 8) && write(0x0203,1,exposure & 255) &&
                  write(0x0204,1,raw >> 8) && write(0x0205,1,raw & 255);
        return write(0x0104,1,0) && ok;
    }
    bool configure(bool) {
        if (!powered || streaming || configured) return false;
        if (rear) {
            if (!startLens() || !table(s5kjns_reset_regs)) return false;
            io.delay(13000);
            if (!table(s5kjns_init_regs) || !table(s5kjns_4080x3072_regs)) return false;
        } else if (!table(gc08a8_init_regs) || !table(gc08a8_3264x2448_regs)) return false;
        configured = controls(1000, 1024);
        return configured;
    }
    bool start() {
        if (!configured || streaming) return false;
        streaming = true;
        return rear ? write(0x6028,2,0x4000) && write(0x0100,2,0x0100) : write(0x0100,1,1);
    }
    bool stop() {
        if (!streaming) return true;
        if (!write(0x0100,1,0)) return false;
        streaming = false;
        return true;
    }
    bool powerOff() {
        bool ok = stop();
        streaming = false;
        if (lens) {
            ok = focus(512) && ok;
            io.delay(7000);
            lens = false;
        }
        if (!rear && resetOwned) { ok = io.reset(false) && ok; io.delay(3000); }
        if (clock) { ok = io.mclk(false) && ok; clock = false; io.delay(10000); }
        if (rear && resetOwned) { ok = io.reset(false) && ok; io.delay(1000); }
        resetOwned = false;
        bool hadLens = count == 4;
        while (count) {
            const auto c = changes[--count];
            enabled &= uint8_t(~(1u << (c.ldo - 1)));
            const bool off = checked(0x0e, enabled ? uint8_t(0x80 | enabled) : initial);
            io.delay(1000);
            if (!off || !checked(2 + c.ldo, c.old)) ok = false;
        }
        if (pmicOwned) { ok = io.chipEnable(false) && ok; pmicOwned = false; }
        if (hadLens) io.delay(100000);
        powered = configured = false;
        return ok;
    }
};
}
