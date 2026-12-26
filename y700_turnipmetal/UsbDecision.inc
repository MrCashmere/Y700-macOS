// SPDX-License-Identifier: BSD-2-Clause-Patent
// Inside the dual-port owner. SELECT precedes the first PC's sibling
// scan. Only the final STATUS commit is evidence of a data decision.
#include "UsbRoute.h"
_Static_assert(SM8750_CONTRACT_FRESH_MS == Y7UsbFreshMs, "USB report lifetime");

static void remember_usb(const Sm8750ChargeContract *c, unsigned reason, uint64_t ms) {
    ports.reason = reason;
    ports.seq = c->seq;
    ports.generation = c->generation;
    ports.failures = c->failures;
    ports.connector = c->connector;
    ports.flags = c->status_flags;
    ports.decided_ms = ms;
}

// The same worker calls this outside receive. ACKs for the other socket
// and resolved notifications can both return 2 without a new sample.
uint64_t y700_data_route(const Sm8750ChargeContract *c, uint64_t now) {
    if (!c->linked || !c->initialized || c->quarantined) return Y7UsbVersion;
    if (ports.pending || ports.looking || ports.draining || c->notify_pending ||
        c->connector_event || c->wanted || c->stage != Sm8750ContractIdle || c->in_flight || c->wire)
        return y7UsbRoute(0, Y7UsbChecking, 0);
    if (!ports.reason || ports.generation != c->generation || ports.seq != c->seq ||
        ports.failures != c->failures || ports.connector != c->connector ||
        ports.flags != c->status_flags) return Y7UsbVersion;
    if (ports.reason == Y7UsbMuxFailed) {
        if (c->status_valid || c->last_error != SM8750_CONTRACT_CHANGED) return Y7UsbVersion;
        if (now < ports.decided_ms || now - ports.decided_ms > Y7UsbFreshMs)
            return y7UsbRoute(0, Y7UsbExpired, 0);
        return y7UsbRoute(0, ports.reason, ports.decided_ms);
    }
    if (!c->status_valid || c->updated_ms != ports.decided_ms ||
        (ports.selected && (!c->connected || ports.selected != c->connector)))
        return Y7UsbVersion;
    if (!sm8750_contract_status_fresh(c, now)) return y7UsbRoute(0, Y7UsbExpired, 0);
    return y7UsbRoute(ports.selected, ports.reason, c->updated_ms);
}
