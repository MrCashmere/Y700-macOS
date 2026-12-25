// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// The existing PMIC worker is the only sender. No new transport or commands.
#pragma once
#include "Y700Pan.h"
#include "PortEvents.h"
#include "ChargeContract.h"
#include "DpPort.h"

extern "C" int y700_dp_attached(void);
extern "C" int y700_dp_alt_mode(void);
extern "C" int y700_dp_snapshot(Sm8750PortEvent *);

namespace y700pan {
// Use the same decoder as the DP worker. A provisional USB/HPD-low PAN
// is authoritative for stopping video but does not complete a reconnect.
static inline bool displayReady(const uint8_t *packet, unsigned size) {
    const auto e=sm8750dp::decodePortEvent(packet,size);
    if (!e.valid || e.port || !e.dp || !e.hpd || e.orientation>1 ||
        (e.svidPayload && e.svidPayload!=e.svid)) return false;
    const auto pin=sm8750dp::pinInfo(e.pin);
    return pin.supported && e.mux==(pin.usb3 ? sm8750dp::kMuxUsb3Dp : sm8750dp::kMuxDp4);
}

// Reserve separate long-edge provisional and ready events. Keep the UCSI
// status/ACK and connector notification between them in the same FIFO.
constexpr unsigned shared = 32, capacity = shared + 7;
static inline unsigned reservation(const uint8_t *packet, unsigned size) {
    if (size < 12) return 0;
    const auto owner=usbc_pan_read(packet);
    const auto type = usbc_pan_read(packet+4), op = usbc_pan_read(packet+8);
    if (owner==SM8750_CONTRACT_OWNER) {
        if (op==SM8750_CONTRACT_NOTIFY && size==24 && !usbc_pan_read(packet+16)) return 64;
        if (type==1 && ((op==SM8750_CONTRACT_READ && (size==64 || size==544)) ||
                       (op==SM8750_CONTRACT_WRITE && size==16))) return 32;
        return 0;
    }
    if (owner!=USBC_PAN_OWNER) return 0;
    if (type == 1 && op == 0x15) return 8;
    if (type == 2 && (op & 0xff) == 0x16 && size >= 16 && packet[12] < 3) {
        if (!packet[12] && displayReady(packet,size)) return 16;
        return 1u << packet[12];
    }
    return 0;
}
// Only scan under pressure, while holding the existing inbox lock. One
// occurrence of each reserved class is free, independent of enqueue order.
template<class Runtime>
static inline bool room(const Runtime &r, const uint8_t *packet, unsigned size) {
    if (r.count < shared) return true;
    if (r.count >= capacity) return false;
    unsigned mask=reservation(packet,size);
    for (unsigned i=0;i<r.count;++i) {
        const auto &f=r.inbox[(r.head+i)%capacity];
        mask |= reservation(f.bytes,f.size);
    }
    unsigned extra=0;
    for (;mask;mask&=mask-1) ++extra;
    return r.count < shared+extra;
}

// At most two optional requests per long-edge attachment. Neither a repeated
// low report nor Alt Mode flapping replenishes the budget. The first request
// waits 1 s. A second waits at least 3 s from the first idle pump after the
// reply or transport refusal. A missing reply never releases the wire slot.
struct Reconnect {
    uint64_t since;
    unsigned requests;
    bool armed, waitIdle, relink;
    void status(uint64_t now) {
        if (!y700_dp_attached()) {
            armed = waitIdle = false;
            requests = 0;
            return;
        }
        Sm8750PortEvent snapshot{};
        if (requests>=2 || !y700_dp_alt_mode() ||
            (y700_dp_snapshot(&snapshot)==1 && displayReady(snapshot.data,snapshot.length))) {
            armed = false;
        } else if (!armed) {
            armed = true;
            since = now;
        }
    }
    bool refresh(UsbcPanState &port, uint64_t now) {
        status(now);
        if (port.enable || port.in_flight || port.pending) return false;
        if (waitIdle) {
            waitIdle = false;
            since = now;
        }
        if (!armed || now < since || now-since < (requests ? 3000u : 1000u)) return false;
        ++requests;
        armed = false;
        waitIdle = true;
        port.enable = 1;
        return true;
    }
};
}
