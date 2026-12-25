// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// The existing PMIC worker is the only sender. No new transport or commands.
#pragma once
#include "Y700Pan.h"
#include "PortEvents.h"
#include "ChargeContract.h"
#include "DpPort.h"
#include "Sm8750Adsp.h"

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
constexpr unsigned shared = 32, capacity = shared + 8;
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
        const auto kind=reservation(f.bytes,f.size);
        // A late reply and a recovery reply can arrive in the same batch.
        if (kind==8 && (mask&8)) mask |= 128;
        mask |= kind;
    }
    unsigned extra=0;
    for (;mask;mask&=mask-1) ++extra;
    return r.count < shared+extra;
}

// At most two optional requests per long-edge attachment. Neither a repeated
// low report nor Alt Mode flapping replenishes the budget. The first request
// waits 1 s. A second waits at least 3 s from the first idle pump after the
// reply or transport refusal. The only exception is a confirmed recovery
// after a new long-edge status transaction, still within the same budget.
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
    bool refresh(UsbcPanState &port, uint64_t now, bool recovery) {
        if (port.enable || (port.in_flight && !recovery) || port.pending) return false;
        if (waitIdle && !recovery) {
            waitIdle = false;
            since = now;
        }
        if (!armed || now < since || now-since < (requests && !recovery ? 3000u : 1000u)) return false;
        ++requests;
        armed = false;
        waitIdle = true;
        port.enable = 1;
        return true;
    }
};

// Owned by the PMIC session, not by UCSI. A PMIC reset clears this with
// the port FIFO. UCSI quarantine, wake and cable changes cannot erase debt.
// 0x15 has no transaction ID. Count replies without attributing them to
// particular sends. One late reply cannot retire two accepted requests.
struct Wire {
    uint64_t sent, probe, confirmed, lastCheck;
    uint32_t writesAtProbe;
    bool woke;

    void accepted(uint64_t now) {
        sent = now;
        probe = confirmed = lastCheck = 0;
        woke = false;
    }
    void invalidate(uint64_t now) {
        if (probe) lastCheck=now;
        probe = confirmed = 0;
    }
    int receive(UsbcPanState &port, const uint8_t *bytes, unsigned n, uint64_t now) {
        const unsigned outstanding = port.in_flight;
        const int result = usbc_pan_receive(&port, bytes, n);
        if (outstanding && !port.in_flight) {
            port.in_flight = uint8_t(outstanding-1);
            // If only one of the two arrived, require a new quiet interval
            // and another independently confirmed STATUS before proceeding.
            accepted(now);
        }
        return result;
    }
    bool checking(const Sm8750ChargeContract &c, uint64_t now) const {
        // Wake adjusts command timestamps across s2idle. Require a new
        // write as well as the readback of the expected long-edge command.
        return probe && c.writes!=writesAtProbe && c.linked && c.initialized && !c.quarantined &&
               c.connector==1 && c.stage==Sm8750ContractStatus &&
               c.command==sm8750_contract_stage_command(&c) && c.wire==2 &&
               c.in_flight==SM8750_CONTRACT_READ && c.command_ms>=probe &&
               c.sent_ms>=c.command_ms && c.sent_ms<=now && now-c.sent_ms<1500;
    }
    void checked(bool checkingStatus, int result, const Sm8750ChargeContract &c, uint64_t now) {
        if (!y700_dp_attached() || !y700_dp_alt_mode() || c.quarantined || result<0) {
            invalidate(now);
        } else if (c.notify_pending || c.connector_event || (c.cci & 0xfeu)) {
            // A CCI event may have been routed to the other connector.
            // It is not yet a stable status even when this read completed.
            confirmed = 0;
        } else if (checkingStatus && result>0 && c.stage==Sm8750ContractAck &&
                   c.next_stage!=Sm8750ContractRejected) {
            confirmed = now;
        }
    }
    bool permit(const UsbcPanState &port, Sm8750ChargeContract &c, bool missing, uint64_t now) {
        if (!port.in_flight || now<sent) return false;
        if (!woke && now-sent>=1500) {
            woke = true;
            sm8750_adsp_wake(); // drain a reply whose IPCC doorbell was lost
        }
        if (port.in_flight!=1 || now-sent<3000 || (!port.pending && !missing) ||
            !c.linked || !c.initialized || c.quarantined ||
            !y700_dp_attached() || !y700_dp_alt_mode()) return false;
        if (!probe) {
            // Request a normal status refresh from the shared owner. Only
            // GET_CONNECTOR_STATUS issued after this point is evidence.
            if (lastCheck && (now<lastCheck || now-lastCheck<3000)) return false;
            probe = lastCheck = now;
            writesAtProbe=c.writes;
            sm8750_contract_refresh(&c);
        }
        return confirmed>=probe && now>=confirmed && now-confirmed<1500 && !c.notify_pending;
    }
};

enum class Action { idle, subscribe, recovering, refused };
template<class Session>
static inline Action pump(Session &s, Sm8750AdspChannel *channel, uint8_t *bytes, uint64_t now) {
    auto &port=s.port;
    s.pan.status(now);
    const bool recovery=s.wire.permit(port,s.contract,s.pan.armed,now);
    if (port.in_flight && !recovery) return Action::idle;
    // Build against a copy. The original request and every queued ACK
    // remain intact on refusal. Never replay an already submitted ACK.
    UsbcPanState next=port;
    const bool optional=!s.contract.quarantined && s.pan.refresh(next,now,recovery);
    if (recovery && !next.pending && !optional) return Action::idle;
    next.in_flight=0;
    const unsigned n=usbc_pan_next(&next,bytes);
    if (!n) return Action::idle;
    // Leave space for UCSI, battery and pen traffic on the shared channel.
    const int rc=(optional || recovery) ? sm8750_adsp_send_keep(channel,bytes,n,3)
                                        : sm8750_adsp_send(channel,bytes,n);
    if (rc) {
        if (recovery) s.wire.invalidate(now);
        return Action::refused;
    }
    next.in_flight=uint8_t(port.in_flight+1);
    port=next;
    s.wire.accepted(now);
    return recovery ? Action::recovering : optional ? Action::subscribe : Action::idle;
}
}
