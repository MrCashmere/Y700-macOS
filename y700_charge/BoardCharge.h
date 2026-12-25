// SPDX-License-Identifier: BSD-2-Clause-Patent
// TB322FC integration of chenyuhao0628/legion-y700-gen4-macos@63bb0b66,
// patch 05, ErhaiPower.cpp. See ../LICENSES/legion-y700-gen4-macos.txt.
#pragma once
#include "EldenChargeLimit.h"

namespace erhaipower {
static_assert(kEldenChargeWriteTag == Y700_FCC_TAG && kEldenFwCtrlClearWriteTag == Y700_FW_TAG);
static_assert(kEldenFccStockUA == Y700_FCC_CEILING);
static_assert(PbmPropBattChgCtrlEn == 24 && PbmPropChargeControlLimit == 10);

// All changes to the model and the one-shot request are serialized by runtime.lock.
// Only the existing GLINK worker may touch PbmState or emit a frame.
struct BoardCharge {
    EldenChargeLimit model{};
    EldenFirmwareProtectionState firmware{};
    EldenChargeMode mode = EldenChargeMode::Stock;
    bool enabled = false, stopping = false, ready = false;
    bool allowed = false, requested = false, valid = false;
    bool fccKnown = false, fccCompatible = false, stopAttempted = false;
    bool verifying = false, verified = false, observedHold = false;
    bool fccReadback = false, mismatch = false, limitConflict = false, awaitingGauge = true;
    uint32_t original = 0;
    uint32_t requestedStart = 0, requestedEnd = 0;
    unsigned inputPort = 0, inputMask = 0;
    bool inputKnown = false, discardBatch = false, rescanning = false;
    bool alternating = false, thermalDemand = false, probeComplete = false;
    uint64_t inputGeneration = 0, sentGeneration = 0, inputChangedAt = 0;
    uint64_t retryHoldAt = 0, issuedAt = 0;
    uint64_t ackAt = 0, fccAckAt = 0, firmwareAt = 0;
    uint64_t requestedAt = 0, observedAt = 0, fccAt = 0;

    bool clearing() const {
        return model.inFlight && model.pendingProperty == PbmPropBattChgCtrlEn;
    }
    bool pending() const {return model.inFlight && !clearing();}
    static bool recent(uint64_t now, uint64_t then, uint64_t age) {
        return then && now >= then && now-then <= age;
    }
    bool controlReady(uint64_t now) const {
        return enabled && !stopping && ready && valid && !alternating && fccKnown && fccCompatible &&
               original == kEldenFccStockUA && !model.restorePending && !model.inFlight && !verifying &&
               recent(now, observedAt, 10000);
    }
    const char *status(uint64_t now) const {
        if (!enabled || stopping) return "disabled";
        if (!ready) return "offline";
        if (!valid || !recent(now, observedAt, 10000)) return "invalid-telemetry";
        if (!fccKnown) return "unknown-fcc";
        if (!fccCompatible || !original) return "unsupported-fcc";
        if (alternating) return "switching-input";
        if (!controlReady(now)) return "recovering";
        return "ready";
    }
    bool canRequest(uint64_t now) const {
        return controlReady(now) && probeComplete && recent(now,firmwareAt,70000) && allowed && !requested &&
               !model.needsRestore() && mode == EldenChargeMode::Stock;
    }
    bool request(const EldenChargeControlRequest &r, uint64_t now) {
        if (!controlReady(now)) return false;
        if (r.hasClearFwCtrl) {
            if (!canRequest(now)) return false;
            requestedStart = firmware.startPct;
            requestedEnd = firmware.endPct;
            requestedAt = now;
            requested = true;
            verified = false;
        } else {
            mode = EldenChargeMode(r.modeValue);
            requested = false; // selecting stock never doubles as a request to clear firmware
        }
        allowed = false;
        return true;
    }
    void wake() {
        ++inputGeneration;
        discardBatch = alternating = false;
        inputPort = inputMask = 0;
        inputKnown = verifying = probeComplete = false;
        awaitingGauge = true;
        valid = requested = allowed = observedHold = verified = false;
        fccKnown = fccCompatible = false;
        observedAt = firmwareAt = fccAt = 0;
        firmware = {};
    }
    static unsigned ports(const PbmState &b) {
        auto state = [&](int id) {
            return pagani_bm_has(&b,id) && (b.value[id] == 0 || b.value[id] == 1)
                ? unsigned(b.value[id]) : 2u;
        };
        return state(PbmUsbOnline) | (state(PbmWlsOnline) << 2);
    }
    bool sameInput(const PbmState &b, unsigned port) const {
        return inputKnown && inputPort == port && inputMask == ports(b);
    }
    // Recheck authority after serialization too. The PBM queue and the
    // service generation alone do not prove that a reading survived sleep.
    bool canSend(const PbmSet &s, uint64_t now) const {
        if (sentGeneration != inputGeneration || !recent(now,issuedAt,2500) ||
            !enabled || !ready || !model.inFlight || fccReadback || awaitingGauge ||
            !fccKnown || !fccCompatible || original != kEldenFccStockUA || !recent(now,fccAt,10000))
            return false;
        if (s.opcode != PBM_OP_BATTERY_SET || s.property != model.pendingProperty ||
            s.value != model.pendingValue) return false;
        if (s.property == PbmPropChargeControlLimit && s.value == original)
            return s.tag == kEldenChargeWriteTag && model.needsRestore();
        if (stopping || !valid || !recent(now,observedAt,10000)) return false;
        if (clearing()) return s.tag == kEldenFwCtrlClearWriteTag && firmwareAt > requestedAt &&
                              firmware.source == EldenFirmwareProtectionSource::BattmgrChargeCtrl &&
                              requestedStart == firmware.startPct && requestedEnd == firmware.endPct &&
                              recent(now,requestedAt,12000) && !s.value;
        return s.property == PbmPropChargeControlLimit && s.tag == kEldenChargeWriteTag && !s.value;
    }
    // A transport ACK only confirms that the request was accepted. Keep
    // ownership of a possible hold until a subsequent GET confirms release.
    void finishFcc(int result, uint64_t now) {
        fccReadback = false;
        mismatch = result != 0;
        model.onAck(result, now);
    }
    bool expire(uint64_t now) {
        bool changed = false;
        if (valid && !recent(now,observedAt,10000)) {
            valid = observedHold = allowed = false;
            firmware.held = false;
            changed = true;
        }
        if (firmwareAt && !recent(now,firmwareAt,70000)) {
            firmwareAt = 0;
            firmware = {};
            verified = allowed = probeComplete = false;
            changed = true;
        }
        if (requested && !recent(now,requestedAt,12000)) {requested = false; changed = true;}
        if (verifying && !recent(now,ackAt,12000)) {verifying = false; changed = true;}
        if (fccReadback && !recent(now,fccAckAt,12000)) {finishFcc(-60,now); changed = true;}
        return changed;
    }
    void reset(PbmState &b, bool linked, uint64_t now) {
        if (ready) {
            const bool thermal = model.thermalHeld;
            const bool modeLatch = model.modeHeld && mode != EldenChargeMode::Bypass;
            const bool interruptedHold = pending() && model.pendingValue == 0;
            if (model.inFlight) model.onSendFailed(now);
            if (interruptedHold) retryHoldAt = model.backoffUntilMs;
            // A potentially accepted hold still needs its first recovery
            // attempt. An interrupted restore must respect the retry timer.
            const auto retryAt = interruptedHold ? 0 : model.backoffUntilMs;
            model.onTransportReset(false);
            model.thermalHeld = thermal;
            model.modeHeld = modeLatch;
            model.backoffUntilMs = retryAt;
            // Bypass fallback is automatic. Do not let decide() classify it
            // as a user mode change and waive the failed-release cooldown.
            if (mode == EldenChargeMode::Bypass) model.lastMode = EldenChargeMode::Stock;
            mode = EldenChargeLimit::modeAfterTransportReset(mode);
        }
        ready = linked;
        wake();
        verifying = fccReadback = mismatch = false;
        if (!model.needsRestore()) original = 0;
        b.y700_control = enabled;
        b.y700_original = 0;
        b.y700_clear = 0;
    }
    void stop() {
        stopping = true;
        requested = allowed = false;
        mode = EldenChargeMode::Stock;
    }
    void ack(const PbmState &b, uint64_t now) {
        const PbmSet &s = b.last_set;
        if (!model.inFlight || fccReadback) return;
        // The worker drains its inbox before running the PBM deadline.
        // Do not turn a late success, even across retention, into a fresh ACK.
        if (sentGeneration != inputGeneration || !recent(now,issuedAt,2500)) {
            if (!clearing()) mismatch = true;
            model.onAck(-60,now);
            return;
        }
        if (s.opcode != PBM_OP_BATTERY_SET || s.property != model.pendingProperty ||
            s.value != model.pendingValue || s.tag != (clearing() ? kEldenFwCtrlClearWriteTag : kEldenChargeWriteTag)) {
            model.onSendFailed(now);
            return;
        }
        if (clearing() && !b.last_set_result) {
            verifying = true;
            ackAt = now;
            probeComplete = false;
        }
        if (!clearing()) {
            observedHold = false;
            if (!b.last_set_result) {
                fccReadback = true;
                fccAckAt = now;
                return;
            }
        }
        model.onAck(b.last_set_result, now);
    }

    // A clear must be authorized by a new, coherent reading of all six optional
    // firmware fields. A failed probe may still leave useful read-only telemetry.
    void step(PbmState &b, const uint64_t *times, unsigned port, uint64_t now, bool completed) {
        if (!ready || b.queued || b.set_in_flight || b.in_flight || (model.inFlight && !fccReadback)) return;
        if (!completed && !stopping) return;
        const bool online = port != 0;
        const uint64_t boundary = inputChangedAt;
        if (completed) {
            // Even a mixed scan can veto a higher target. Only the normal
            // fresh path below may lift that veto after a cable transition.
            if (pagani_bm_has(&b,PbmChargeLimitMax) &&
                recent(now,times[PbmChargeLimitMax],70000) &&
                b.value[PbmChargeLimitMax] < int32_t(kEldenFccStockUA)) limitConflict = true;
            if (discardBatch) {
                discardBatch = false;
                if (b.cursor >= PbmFields) pagani_bm_refresh(&b,1);
                return;
            }
            const bool changed = inputKnown && !sameInput(b,port);
            // With two supplies live, the higher measured current can move
            // between sockets on every poll. Never use a mixed first scan.
            // Subsequent full scans may service battery safety only.
            constexpr unsigned bothOnline = 1u | (1u << 2);
            const bool leaders = changed && rescanning && port && inputPort &&
                port != inputPort && inputMask == bothOnline && ports(b) == bothOnline;
            if (changed) wake();
            alternating = leaders;
            inputKnown = true;
            inputPort = port;
            inputMask = ports(b);
            if (changed) {
                // USB and WLS come after battery fields. This scan can carry
                // temperature, SOC and firmware values from the old cable.
                b.y700_original = 0;
                inputChangedAt = now;
                // Both live ports can alternate as their currents fluctuate.
                // Never allow that to create an unbounded stream of probes.
                if (!rescanning) pagani_bm_refresh(&b,1);
                rescanning = true;
                if (!alternating) return;
            } else rescanning = false;
        }
        auto fresh = [&](int id, uint64_t ms = 10000) {
            return pagani_bm_has(&b,id) && times[id] >= boundary && recent(now,times[id],ms);
        };
        const auto *v = b.value;
        if (alternating) {
            auto live = [&](int on, int voltage) {
                return fresh(on) && v[on] == 1 && fresh(voltage) &&
                    v[voltage] >= 3500000 && v[voltage] <= 22000000;
            };
            if (!live(PbmUsbOnline,PbmUsbVoltage) || !live(PbmWlsOnline,PbmWlsVoltage)) return;
        }
        EldenChargeInput in{};
        in.enabled = enabled;
        in.ready = ready;
        in.stopping = stopping;
        in.mode = mode;
        in.online = online;
        in.socCenti = fresh(PbmCapacity) && v[PbmCapacity] >= 0 ? uint32_t(v[PbmCapacity]) : 10001u;
        in.tempCentiC = fresh(PbmTemperature) ? v[PbmTemperature] : INT32_MIN;
        valid = !b.layout_assumed && b.layout != PbmLayoutUnknown &&
                fresh(PbmPresent) && v[PbmPresent] == 1 && in.socCenti <= 10000 &&
                fresh(PbmVoltage) && v[PbmVoltage] >= 2500000 && v[PbmVoltage] <= 5000000 &&
                fresh(PbmCurrent) && v[PbmCurrent] != INT32_MIN &&
                in.tempCentiC > -4000 && in.tempCentiC <= 9000 &&
                fresh(PbmStatus) && v[PbmStatus] >= 1 && v[PbmStatus] <= 4;
        in.telemetryValid = valid;
        // The low-pack handoff suspends the host hold. Only an actual
        // cooling observation can end its thermal hysteresis.
        if (enabled && valid && completed) {
            if (in.tempCentiC >= kEldenOverTempHoldCentiC) thermalDemand = true;
            if (in.tempCentiC <= kEldenOverTempResumeCentiC) thermalDemand = false;
            if (thermalDemand && online && in.socCenti > kEldenEmergencySocCenti)
                model.thermalHeld = true;
        }
        observedAt = now;
        const int critical[] = {PbmStatus,PbmPresent,PbmCapacity,PbmVoltage,PbmCurrent,PbmTemperature};
        for (int id : critical) if (times[id] < observedAt) observedAt = times[id];
        // The only supported nonzero target is the measured factory ceiling.
        // Never replace a different observed limit with an assumed 13 A value.
        fccKnown = fresh(PbmChargeLimit);
        fccAt = fccKnown ? times[PbmChargeLimit] : 0;
        if (fccKnown && times[PbmChargeLimit] < observedAt) observedAt = times[PbmChargeLimit];
        if (fccReadback && fccKnown && completed && times[PbmChargeLimit] > fccAckAt)
            finishFcc(uint32_t(v[PbmChargeLimit]) == model.pendingValue ? 0 : -5, now);
        if (fresh(PbmChargeLimitMax,70000))
            limitConflict = v[PbmChargeLimitMax] < int32_t(kEldenFccStockUA);
        const bool ceiling = fccKnown && v[PbmChargeLimit] == int32_t(kEldenFccStockUA);
        const bool ownZero = fccKnown && v[PbmChargeLimit] == 0 && model.needsRestore() && original;
        fccCompatible = (ceiling || ownZero) && !limitConflict;
        // A lost release ACK or a reset can leave the factory ceiling already
        // in place. Avoid sending another SET and don't credit the lost ACK.
        if (completed && valid && fccCompatible && ceiling && !model.inFlight && model.needsRestore()) {
            if (model.isHeld()) {
                model.backoffUntilMs = now+kEldenWriteCooldownMs;
                mismatch = true;
            }
            model.appliedFccUA = original;
            model.dirty = model.held = model.restorePending = false;
        }
        if (completed && valid && fccCompatible) awaitingGauge = false;
        if (!model.needsRestore()) original = valid && fccCompatible && ceiling ? kEldenFccStockUA : 0;
        b.y700_original = fccCompatible ? original : 0;
        const bool confirmedZero = ownZero && model.appliedFccUA == kEldenFccHoldUA;
        observedHold = valid && confirmedZero;

        EldenFirmwareProtectionInput fw{};
        fw.online = online && valid;
        fw.hostHeld = observedHold;
        fw.batteryFull = fresh(PbmStatus) && v[PbmStatus] == 4;
        fw.socCenti = in.socCenti;
        fw.netCurrentUA = -int64_t(v[PbmCurrent]);
        fw.chargeType = fresh(PbmChargeType) ? uint32_t(v[PbmChargeType]) : UINT32_MAX;
        fw.hasBattCtrlEn = in.hasBattCtrlEn = fresh(PbmChgCtrlEn,70000);
        fw.battCtrlEn = in.battCtrlEn = uint32_t(v[PbmChgCtrlEn]);
        fw.hasBattCtrlStart = fresh(PbmChgCtrlStart,70000);
        fw.battCtrlStart = uint32_t(v[PbmChgCtrlStart]);
        fw.hasBattCtrlEnd = fresh(PbmChgCtrlEnd,70000);
        fw.battCtrlEnd = uint32_t(v[PbmChgCtrlEnd]);
        fw.hasLenovoChgEn = fresh(PbmLenovoChgEn,70000);
        fw.lenovoChgEn = uint32_t(v[PbmLenovoChgEn]);
        fw.hasLenovoNormal = fresh(PbmLenovoBpNormal,70000);
        fw.lenovoNormalRaw = uint32_t(v[PbmLenovoBpNormal]);
        fw.hasLenovoEu = fresh(PbmLenovoBpEu,70000);
        fw.lenovoEuRaw = uint32_t(v[PbmLenovoBpEu]);
        firmware = evaluateFirmwareProtection(fw);
        firmwareAt = 0;
        for (int id=PbmChgCtrlEn; id<=PbmLenovoBpEu; ++id)
            if (fresh(id,70000) && (!firmwareAt || times[id] < firmwareAt)) firmwareAt = times[id];
        if (verifying && (times[PbmChgCtrlEn] > ackAt || now < ackAt || now-ackAt > 12000)) {
            verified = now >= ackAt && now-ackAt <= 12000 && times[PbmChgCtrlEn] > ackAt &&
                       in.hasBattCtrlEn && in.battCtrlEn == 0;
            verifying = false;
        }
        if (!in.hasBattCtrlEn || in.battCtrlEn != 0) verified = false;
        const auto normal = decodeLenovoProtectionWindow(fw.lenovoNormalRaw);
        const auto eu = decodeLenovoProtectionWindow(fw.lenovoEuRaw);
        // A missing optional field is not evidence that no policy exists.
        // Disabled windows may be empty or retain the factory thresholds.
        probeComplete = !alternating && firmwareAt > ackAt &&
            fw.hasBattCtrlEn && fw.battCtrlEn <= 1 && fw.hasBattCtrlStart && fw.hasBattCtrlEnd &&
            (fw.battCtrlEn ? (fw.battCtrlStart < fw.battCtrlEnd &&
                 fw.battCtrlEnd >= ChargeModel::kLimitMin && fw.battCtrlEnd < ChargeModel::kLimitMax) :
                 (fw.battCtrlStart <= fw.battCtrlEnd && fw.battCtrlEnd <= 100)) &&
            fw.hasLenovoChgEn && fw.lenovoChgEn <= 1 &&
            fw.hasLenovoNormal && fw.hasLenovoEu && normal.valid && eu.valid &&
            (!normal.enabled || normal.endPct < 100) && (!eu.enabled || eu.endPct < 100);
        allowed = probeComplete && controlReady(now) && online && !fw.batteryFull &&
                  mode == EldenChargeMode::Stock && !model.needsRestore() && !model.thermalHeld &&
                  now >= model.backoffUntilMs && now >= retryHoldAt && fresh(PbmHealth) && v[PbmHealth] == 1 &&
                  fresh(PbmChargeType) && fw.chargeType <= 9 &&
                  fw.netCurrentUA >= -int64_t(original) && fw.netCurrentUA <= int64_t(original) &&
                  in.tempCentiC > 0 && in.tempCentiC <= kEldenOverTempResumeCentiC &&
                  in.socCenti > kEldenEmergencySocCenti && in.socCenti < 10000 &&
                  firmware.source == EldenFirmwareProtectionSource::BattmgrChargeCtrl &&
                  in.battCtrlEn == 1 && fw.hasBattCtrlStart && fw.battCtrlStart < fw.battCtrlEnd &&
                  fw.hasLenovoChgEn && fw.lenovoChgEn <= 1 && fw.hasLenovoNormal && fw.hasLenovoEu &&
                  normal.valid && !normal.enabled && eu.valid && !eu.enabled;
        if (requested) {
            // The user authorized this exact BATTMGR window. Another valid
            // window reported since the click needs a new confirmation.
            allowed = allowed && requestedStart == fw.battCtrlStart && requestedEnd == fw.battCtrlEnd;
            bool freshRequest = times[PbmStatus] > requestedAt;
            for (int i = PbmChgCtrlEn; i <= PbmLenovoBpEu; ++i)
                freshRequest &= times[i] > requestedAt;
            if (!allowed || freshRequest) {
                in.clearFwCtrlRequested = allowed && freshRequest;
                requested = false;
                allowed = false;
            }
        }
        if (!enabled || !b.y700_original || fccReadback || awaitingGauge ||
            (stopping && stopAttempted)) return;
        if (alternating && !stopping) {
            const bool emergency = in.socCenti <= kEldenEmergencySocCenti;
            if (!valid || !(emergency ? ownZero : thermalDemand)) return;
        }
        // On reconnect the first cycle only identifies the layout. Wait for a
        // fresh gauge before acting, even when the previous owner held FCC=0.
        if ((model.restorePending && !valid) || (model.needsRestore() && ceiling)) return;
        // A reset may require an immediate handoff of an uncertain zero.
        // It must not permit another pause at the normal factory ceiling.
        if (!stopping && ceiling && now < retryHoldAt) return;
        // A missing temperature or a port timeout is not evidence of
        // cooling or unplug. Keep our hold until fresh data, a low pack,
        // a confirmed unplug or a shutdown requires handing back control.
        const bool unplugged = fresh(PbmUsbOnline) && !v[PbmUsbOnline] &&
                               fresh(PbmWlsOnline) && !v[PbmWlsOnline];
        if (!stopping && model.needsRestore() && in.socCenti > kEldenEmergencySocCenti &&
            !unplugged && (!online || !valid)) return;
        if (model.restorePending && !stopping && valid && online && ownZero) {
            // Restore priority in the generic model would otherwise release
            // a hot battery for a full sampling period after every PD reset.
            auto policy = model;
            policy.restorePending = false;
            uint32_t pct = 0;
            if (confirmedZero && policy.evaluateHold(in, pct)) {
                model.thermalHeld = policy.evaluateThermalHold(in);
                model.restorePending = false;
            } else if (!confirmedZero && policy.evaluateThermalHold(in)) {
                // No ACK means we cannot advertise a confirmed pause, but
                // this is still too hot to raise a measured zero limit.
                model.thermalHeld = true;
                return;
            }
        }
        if (unplugged && valid) {
            if (in.tempCentiC <= kEldenOverTempResumeCentiC) model.thermalHeld = false;
            if (in.socCenti <= kEldenEmergencySocCenti ||
                (mode == EldenChargeMode::Limit80 && in.socCenti <= 7600) ||
                (mode == EldenChargeMode::Window4060 && in.socCenti <= 4000)) model.modeHeld = false;
        }
        if (!stopping && !model.needsRestore() && (!valid || !online)) return;
        // Returning the FCC on detach must not be interpreted as cooling
        // or crossing a lower SOC threshold. Keep each latch independently.
        const bool detached = !stopping && unplugged && in.socCenti > kEldenEmergencySocCenti;
        const bool hot = detached && model.thermalHeld &&
                         (!valid || in.tempCentiC > kEldenOverTempResumeCentiC);
        const bool band = detached && model.modeHeld && mode == model.lastMode &&
            ((mode == EldenChargeMode::Limit80 && in.socCenti > 7600) ||
             (mode == EldenChargeMode::Window4060 && in.socCenti > 4000));
        auto w = model.decide(in, now);
        if (hot) model.thermalHeld = true;
        if (band) model.modeHeld = true;
        if (!w.valid) return;
        sentGeneration = inputGeneration;
        issuedAt = now;
        if (stopping) stopAttempted = true;
        allowed = false;
        b.y700_clear = in.clearFwCtrlRequested && w.property == PbmPropBattChgCtrlEn;
        if (pagani_bm_set(&b,w.opcode,w.property,w.value,w.tag)) {
            b.y700_clear = 0;
            model.onSendFailed(now);
        }
    }
};
} // namespace erhaipower
