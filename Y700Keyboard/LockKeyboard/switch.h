// SPDX-License-Identifier: MIT
#pragma once

enum Session { UNKNOWN = -1, DESKTOP, LOCKED, ASLEEP };
enum Action { IDLE, TO_PORTRAIT, SHOW_NATIVE, RESTORE };

// Keep the original angle only for a rotation initiated by this process.
// An unavailable session (sleep, user switching) is never an unlock.
typedef struct {
    int original, handled, attempts, restores;
    unsigned display;
} Switch;

static inline enum Action step(Switch *s, enum Session state, unsigned panel, int angle) {
    if (state == UNKNOWN || !panel) return IDLE;
    // The display cannot always be rotated while asleep. Never exhaust the
    // retry allowance before wake or discard the angle to restore on unlock.
    if (state == ASLEEP) {
        s->attempts = s->restores = s->handled = 0;
        return IDLE;
    }
    if (state == DESKTOP) {
        if (s->original && panel == s->display && angle == 0 && s->restores++ < 2)
            return RESTORE;
        *s = (Switch){0};
        return IDLE;
    }
    if (s->handled) return IDLE;
    if (angle == 0) {
        s->handled = 1;
        s->attempts = 0;
        return SHOW_NATIVE;
    }
    if (angle != 90 && angle != 180 && angle != 270) return IDLE;
    if (s->attempts >= 2 || (s->display && panel != s->display)) return IDLE;
    if (!s->original) {
        s->original = angle;
        s->display = panel;
    }
    s->attempts++;
    return TO_PORTRAIT;
}
