// SPDX-License-Identifier: BSD-2-Clause-Patent
// Ordinary battery notifications follow onepluspad-2pro-macos 8e6a69cf, PowerSource.cpp.
// PBM reads, reserve decisions and emergency notifications remain per sample.
#pragma once
#include "PowerSourceMap.h"

namespace erhaipower {
struct BatteryUpdates {
    uint64_t last = 0;
    int64_t percent = -1;
    bool charging = false, full = false, held = false, present = false;
    bool usb = false, wls = false, online = false, contract = false;
    AdapterKind adapter = AdapterKind::None;

    bool due(const PbmState &b, const ChargeView &view, const PowerValues &p,
             const ReserveView &prior, const ReserveView &r, uint64_t now, bool newPack) {
        const bool longEdge = pagani_bm_has(&b,PbmUsbOnline) && b.value[PbmUsbOnline] == 1;
        const bool shortEdge = pagani_bm_has(&b,PbmWlsOnline) && b.value[PbmWlsOnline] == 1;
        const bool installed = b.value[PbmPresent] == 1;
        if (!newPack && now >= last && now - last < 1000 && percent == p.percent &&
            charging == p.charging && full == p.full && held == view.limitHeld && present == installed &&
            usb == longEdge && wls == shortEdge && online == p.online && contract == p.contractKnown &&
            adapter == p.adapterKind && r.external == prior.external && r.warn == prior.warn &&
            r.critical == prior.critical)
            return false;
        last = now;
        percent = p.percent;
        charging = p.charging;
        full = p.full;
        held = view.limitHeld;
        present = installed;
        usb = longEdge;
        wls = shortEdge;
        online = p.online;
        contract = p.contractKnown;
        adapter = p.adapterKind;
        return true;
    }
};
}
