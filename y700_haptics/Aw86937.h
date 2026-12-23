// SPDX-License-Identifier: BSD-2-Clause-Patent
// TB322FU / elden. Register addresses from AW86937 (AW8693x) documentation in
// h0cheung/tb322fc-linux-kernel, drivers/input/misc/aw86927.c, bf96c3d40489.
// No vendor waveform data here. Input must also be SHA-256 pinned by inputs.py.
#pragma once
#include <stdint.h>

namespace y700aw {
constexpr unsigned size = 1436;
constexpr unsigned base = 0x0800;
constexpr unsigned payload = size - 4;
constexpr unsigned oneShot = 4;
constexpr unsigned gain = 0x20;

constexpr unsigned word(const uint8_t *p) {
    return unsigned(p[0]) << 8 | p[1];
}
constexpr bool valid(const uint8_t *p, unsigned n) {
    if (n != size || word(p) != 0x80fc || word(p+2) != base || p[4] != 1)
        return false;
    unsigned checksum = 0;
    for (unsigned i = 2; i != size; ++i) checksum += p[i];
    if ((checksum & 65535) != word(p)) return false;
    unsigned next = base + 21;
    for (unsigned i = 5; i != 25; i += 4) {
        const unsigned start = word(p+i), last = word(p+i+2);
        if (start != next || start > last || last >= base + payload) return false;
        next = last + 1;
    }
    return next == base + payload;
}

// Caller serializes the complete transaction. No hard interrupt processing.
// Each bit is an independent physical actuator, left=bit0, right=bit1.
template <typename IO>
struct Pair {
    IO &io;
    unsigned warm = 0;
    unsigned fault = 0;
    unsigned observed = 0;

    bool set(unsigned i, uint8_t reg, uint8_t v) {
        return io.write(i, reg, &v, 1);
    }
    bool update(unsigned i, uint8_t reg, unsigned mask, uint8_t v) {
        uint8_t old;
        return io.read(i, reg, &old, 1) && set(i, reg, (old & ~mask) | v);
    }
    bool verify(unsigned i, uint8_t reg, unsigned mask, uint8_t v) {
        uint8_t actual;
        return io.read(i, reg, &actual, 1) && (actual & mask) == v;
    }
    bool identify(unsigned i) {
        uint8_t id[2];
        return io.read(i, 0x57, id, 2) && word(id) == 0x9370;
    }
    bool healthy(unsigned i, bool playing=false) {
        uint8_t irq;
        if (!io.read(i, 2, &irq, 1)) return false;
        fault |= (irq & 0xe6u) << (i*8);
        if (irq & 0xe6u) return false;
        // SYSINT is read-to-clear. A short one-shot can already be done by
        // the first sample. A GO ACK alone does not establish playback.
        if (playing && !(observed & (1u<<i))) {
            uint8_t state=0;
            if (!(irq & 1u) && !io.read(i, 0x3f, &state, 1)) return false;
            if ((irq & 1u) || (state & 15)) observed |= 1u<<i;
        }
        return true;
    }
    bool stop(unsigned i) {
        // AW8693x: GO in STOP mode. PLAYCFG4=2 is for AW86927 only.
        // A failed mode write must never turn our STOP into a replay.
        if (!update(i, 8, 3, 3) || !verify(i, 8, 3, 3) || !set(i, 9, 1)) return false;
        for (unsigned t = 0; t < 10; ++t) {
            uint8_t state;
            if (!io.read(i, 0x3f, &state, 1)) return false;
            if (!(state & 15)) return true;
            io.sleep(1);
        }
        return false;
    }
    bool seek(unsigned i, unsigned addr) {
        return update(i, 0x40, 0x0f, uint8_t(addr >> 8)) && set(i, 0x41, uint8_t(addr));
    }
    bool check(unsigned i, const uint8_t *data, unsigned offset, unsigned n, bool *blank=nullptr) {
        if (!seek(i, base+offset)) return false;
        while (n) {
            uint8_t buf[16];
            const unsigned count = n > 16 ? 16 : n;
            if (!io.allowed() || !io.read(i, 0x42, buf, count)) return false;
            if (blank && offset==0 && count==16) {
                bool erased=buf[0]==0 || buf[0]==255;
                for (unsigned j=1; j<count; ++j) erased &= buf[j]==buf[0];
                *blank=erased;
            }
            for (unsigned j=0; j<count; ++j)
                if (buf[j] != data[offset+j]) return false;
            n -= count;
            offset += count;
        }
        return true;
    }
    bool program(unsigned i, const uint8_t *data) {
        if (!update(i, 0x2d, 15, base >> 8) || !set(i, 0x2e, uint8_t(base))) return false;
        if (warm & (1u << i)) {
            // Check all five descriptors, the entire selected wave and end marker.
            constexpr unsigned offset = 5 + 4*(oneShot-1);
            const unsigned first = word(data+offset-4);
            const unsigned last = word(data+offset-2);
            bool erased=false;
            if (check(i, data, 0, 21, &erased))
                return check(i, data, first-base, last-first+1)
                    && check(i, data, payload-16, 16);
            // Power collapse can erase SRAM while the AP retains the warm
            // mask. Never retry a bus failure or random corruption as a reset.
            if (!erased || !identify(i) || !verify(i, 0x45, 4, 4)) return false;
            warm &= ~(1u<<i);
        }
        if (!seek(i, base)) return false;
        for (unsigned j=0; j<payload; j+=16) {
            const unsigned n = payload-j < 16 ? payload-j : 16;
            if (!io.allowed() || !io.write(i, 0x42, data+j, n)) return false;
        }
        return check(i, data, 0, payload);
    }
    bool prepare(unsigned i, const uint8_t *image) {
        if (!stop(i) || !healthy(i) ||
            !set(i, 0x4a, 0xbf) || !set(i, 0x4b, 0x32) ||
            !update(i, 0x46, 0x61, 1) || !update(i, 6, 0x3f, 9) ||
            !update(i, 0x45, 4, 4)) return false;
        io.sleep(1);
        if (!verify(i, 0x45, 4, 4) || !program(i, image+4) || !update(i, 0x45, 4, 0)) return false;
        warm |= 1u << i;
        return update(i, 8, 7, 0) && set(i, 7, gain) && set(i, 0x0a, oneShot) &&
               set(i, 0x0b, 0) && set(i, 0x12, 0) &&
               verify(i, 0x4a, 255, 0xbf) && verify(i, 0x4b, 255, 0x32) &&
               verify(i, 0x46, 0x61, 1) && verify(i, 0x2d, 15, base>>8) &&
               verify(i, 0x2e, 255, uint8_t(base)) &&
               verify(i, 6, 0x3f, 9) && verify(i, 7, 255, gain) &&
               verify(i, 8, 7, 0) && verify(i, 0x0a, 255, oneShot) &&
               verify(i, 0x0b, 255, 0) && verify(i, 0x12, 255, 0) &&
               verify(i, 0x45, 4, 0) && healthy(i);
    }
    bool play(unsigned mask, const uint8_t *image, unsigned n) {
        observed = fault = 0;
        if (!mask || mask > 3 || !valid(image, n) || !io.allowed()) return false;
        unsigned known = 0;
        bool ok = true;
        for (unsigned i=0; i<2; ++i) if (mask & (1u<<i)) {
            if (!identify(i)) { ok = false; break; }
            known |= 1u<<i;
        }
        if (!ok) { warm &= ~mask; return false; }
        for (unsigned i=0; ok && i<2; ++i)
            if (mask & (1u<<i)) ok = io.allowed() && prepare(i, image);
        // Two adjacent bus writes. Neither actuator starts before both are ready.
        for (unsigned i=0; ok && i<2; ++i)
            if (mask & (1u<<i)) ok = io.allowed() && set(i, 9, 1);
        for (unsigned t=0; ok && t<4; ++t) {
            io.sleep(2);
            if (!io.allowed()) { ok=false; break; }
            for (unsigned i=0; ok && i<2; ++i)
                if (mask & (1u<<i)) ok = healthy(i,true);
        }
        ok = ok && observed==mask;
        for (unsigned i=0; i<2; ++i) if (known & (1u<<i)) {
            const bool stopped = stop(i);
            const bool normal = update(i, 0x45, 4, 0);
            if (!stopped || !normal || !healthy(i)) {
                io.reset(i);
                ok = false;
            }
        }
        if (!ok) warm &= ~mask;
        return ok;
    }
};
} // namespace y700aw
