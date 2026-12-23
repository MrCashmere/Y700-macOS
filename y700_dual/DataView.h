// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "UsbcObservation.h"

// One observer for USB data only. A pending UCSI notification may be the
// completion of our own command. Retain the original, bounded status lifetime;
// the host still requires a new status on a connector change. Never change
// the worker's PD authorization, generation, validity or expiry.
static inline Sm8750UsbcObservation y700_data_view(const Sm8750ChargeContract *c, int ready, uint64_t now)
{
    if (c->notify_pending && c->status_valid && !c->connector_event && !c->quarantined) {
        Sm8750ChargeContract data = *c;
        data.notify_pending = 0;
        return sm8750_usbc_observe(&data,1,ready,now);
    }
    return sm8750_usbc_observe(c,1,ready,now);
}
