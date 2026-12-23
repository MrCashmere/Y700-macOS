// SPDX-License-Identifier: BSD-2-Clause-Patent
// Adapted from y700-macos/drivers/soc/power/UsbcPan.h. The PMIC worker
// drains up to 32 queued messages before its next pump. It can receive a
// second connector and multiple notifications for one connector before
// the response to its last enable/ACK.
#pragma once
#include <stdint.h>

extern "C" void y700_pan_reset(void);
static constexpr uint32_t USBC_PAN_OWNER = 0x800cu;
static constexpr unsigned Y700_PAN_DEPTH = 64;
struct UsbcPanState {
    uint8_t enable, pending, in_flight, port;
    uint8_t head = 0, queue[Y700_PAN_DEPTH] = {};
    // The firmware ACK contains only a port number. Preserve per-port
    // ACK counts beyond two full worker inboxes, draining them fairly.
    uint8_t next = 0;
    uint32_t overflow[3] = {};
};
enum { UsbcPanIgnored, UsbcPanNotified };

static inline uint32_t usbc_pan_read(const uint8_t *b) {
    return uint32_t(b[0]) | uint32_t(b[1]) << 8 | uint32_t(b[2]) << 16 | uint32_t(b[3]) << 24;
}

static inline int usbc_pan_receive(UsbcPanState *s, const uint8_t *b, unsigned size) {
    if (!s || !b || size < 12 || usbc_pan_read(b) != USBC_PAN_OWNER) return UsbcPanIgnored;
    const uint32_t type = usbc_pan_read(b + 4), op = usbc_pan_read(b + 8);
    if (type == 2 && (op & 0xffu) == 0x16u && size >= 16) {
        const uint8_t id = b[12];
        // Keep the wire decoder's historical Notified result. No ACK
        // can be sent to a nonexistent Qualcomm connector.
        if (id >= 3) return UsbcPanNotified;
        if (s->pending < Y700_PAN_DEPTH) {
            s->queue[(s->head + s->pending) % Y700_PAN_DEPTH] = id;
            ++s->pending;
        } else if (s->overflow[id] < UINT32_MAX) {
            ++s->overflow[id];
        }
        return UsbcPanNotified;
    }
    if (type == 1 && op == 0x15u) s->in_flight = 0;
    return UsbcPanIgnored;
}

// The caller snapshots this entire value before calling next, restoring
// it on transport failure. Only a matching 0x15 response releases the slot.
static inline unsigned usbc_pan_next(UsbcPanState *s, uint8_t *b) {
    if (!s || !b || s->in_flight || (!s->pending && !s->enable)) return 0;
    const bool ack = s->pending != 0;
    if (ack) {
        s->port = s->queue[s->head];
        s->head = uint8_t((s->head + 1u) % Y700_PAN_DEPTH);
        --s->pending;
        for (unsigned i = 0; i < 3; ++i) {
            const auto id = uint8_t((s->next + i) % 3u);
            if (s->overflow[id]) {
                s->queue[(s->head + s->pending) % Y700_PAN_DEPTH] = id;
                ++s->pending;
                --s->overflow[id];
                s->next = uint8_t((id + 1u) % 3u);
                break;
            }
        }
    } else {
        s->enable = 0;
    }
    const uint32_t words[] = {USBC_PAN_OWNER, 1u, 0x15u,
                              ack ? 0x11u : 0x10u, ack ? uint32_t(s->port) : 0u, 0u};
    for (unsigned i = 0; i != 6; ++i)
        for (unsigned j = 0; j != 4; ++j) b[4*i+j] = uint8_t(words[i] >> (8*j));
    s->in_flight = 1;
    return 24;
}
