// SPDX-License-Identifier: BSD-2-Clause-Patent
// FC offline gesture qualification only. No HID injection, power management,
// IRQ, device I/O or authentication operation.
#pragma once
#include "Nt36536Report.h"
#include "../y700_native/Panel.h"

namespace fcgesture {

struct Conditions {
    bool optedIn = false;
    bool displayDark = false;
    bool coverOpen = false;
    bool systemAwake = false;
    bool interruptReady = false;
    bool controllerReady = false;
    bool penClear = false;

    bool eligible() const {
        return optedIn && displayDark && coverOpen && systemAwake &&
               interruptReady && controllerReady && penClear;
    }
};

class DoubleTapIntent {
    // Qualification thresholds in controller-native FC panel pixels and
    // monotonic milliseconds, not hardware-measured defaults.
    static constexpr uint64_t settleMs = 320, tapMinMs = 30, tapMaxMs = 180,
                              gapMinMs = 45, gapMaxMs = 300, quietMs = 1000;
    static constexpr unsigned motionPx = 80, separationPx = 160;
    enum class Phase { waitEmpty, ready, first, between, second };
    Phase phase = Phase::waitEmpty;
    bool armed = false;
    uint64_t last = 0, entered = 0, started = 0, released = 0, emitted = 0;
    bool cooling = false;
    unsigned initialX = 0, initialY = 0, activeX = 0, activeY = 0, activeId = 0;

    struct Frame {
        bool valid = false;
        unsigned id = 0, status = 0, x = 0, y = 0;
    };

    static Frame inspect(const uint8_t *p, unsigned length, bool wide) {
        // Existing FC checksum covers the 65-byte touch prefix only.
        // Pen status is a required separate observation in Conditions.
        if (!nt36536_touch_checksum_ok(p, length) ||
            nt36536_watchdog_report(p, length)) return {};
        bool recovery = true;
        for (unsigned i = 0; i < 6; ++i) recovery &= p[i] == 0x77;
        if (recovery) return {};
        Frame f{true, 0, 0, 0, 0};
        // Match Packet.h coordinate decoding, but be stricter than the
        // production HID router: ambiguous/reserved/duplicate slots cannot
        // count as a new press or as a confirmed release.
        for (unsigned slot = 0; slot < 10; ++slot) {
            const auto *q = p + 6 * slot;
            if (!q[0]) continue;
            const unsigned id = q[0] >> 3, status = q[0] & 7;
            if (id == 0 || id > 10 || status < 1 || status > 3 || f.id) return {};
            f.id = id;
            f.status = status;
            if (status == 3) continue; // release coordinate is immaterial
            f.x = wide ? ((q[1] << 8) | q[2]) / 10 : (q[1] << 4) | (q[3] >> 4);
            f.y = wide ? ((q[3] << 8) | q[4]) / 10 : (q[2] << 4) | (q[3] & 15);
            if (f.x >= Y7_PANEL_W || f.y >= Y7_PANEL_H) return {};
        }
        return f;
    }

    static bool near(unsigned x, unsigned y, unsigned a, unsigned b, unsigned radius) {
        const int64_t dx = int64_t(x) - a, dy = int64_t(y) - b;
        return dx * dx + dy * dy <= int64_t(radius) * radius;
    }

    void clear(Phase next) {
        phase = next;
        started = released = 0;
        initialX = initialY = activeX = activeY = activeId = 0;
    }

    void press(const Frame &f, uint64_t now, bool second) {
        if (!second) {
            initialX = f.x;
            initialY = f.y;
        }
        activeX = f.x;
        activeY = f.y;
        activeId = f.id;
        started = now;
        phase = second ? Phase::second : Phase::first;
    }

public:
    // The observer MUST feed every known eligibility transition, not just
    // touch frames. A new eligible epoch never preserves earlier contacts.
    // Calling with no report updates eligibility without fabricating release.
    bool observe(uint64_t now, const Conditions &c,
                 const uint8_t *p = nullptr, unsigned length = 0, bool wide = false) {
        if (!c.eligible()) {
            armed = cooling = false;
            clear(Phase::waitEmpty);
            return false;
        }
        if (!armed || now < last) {
            armed = true;
            cooling = false;
            entered = now;
            clear(Phase::waitEmpty);
        }
        last = now;
        if (!p && !length) return false;
        const Frame f = inspect(p, length, wide);
        if (!f.valid) {
            clear(Phase::waitEmpty);
            return false;
        }
        if (now - entered < settleMs || (cooling && now - emitted < quietMs)) {
            clear(Phase::waitEmpty);
            return false;
        }
        cooling = false;
        const bool empty = !f.id;
        if (phase == Phase::waitEmpty) {
            if (empty) clear(Phase::ready);
            return false;
        }
        if (phase == Phase::ready) {
            if (f.status == 1) press(f, now, false);
            else if (!empty) clear(Phase::waitEmpty);
            return false;
        }
        if (phase == Phase::between) {
            if (empty) return false;
            if (f.status != 1 || now - released < gapMinMs) {
                clear(Phase::waitEmpty);
                return false;
            }
            const bool second = now - released <= gapMaxMs &&
                near(f.x, f.y, initialX, initialY, separationPx);
            press(f, now, second);
            return false;
        }
        if (empty || (f.status == 3 && f.id == activeId)) {
            const bool valid = now - started >= tapMinMs && now - started <= tapMaxMs;
            const bool complete = valid && phase == Phase::second;
            if (valid && !complete) {
                released = now;
                activeX = activeY = activeId = 0;
                phase = Phase::between;
            } else {
                clear(empty ? Phase::ready : Phase::waitEmpty);
            }
            if (complete) {
                cooling = true;
                emitted = now;
                clear(Phase::waitEmpty);
            }
            return complete;
        }
        if (f.id != activeId || f.status != 2 || now - started > tapMaxMs ||
            !near(f.x, f.y, activeX, activeY, motionPx)) clear(Phase::waitEmpty);
        return false;
    }
};
} // namespace fcgesture
