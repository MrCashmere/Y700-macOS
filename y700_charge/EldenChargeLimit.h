// SPDX-License-Identifier: BSD-2-Clause-Patent
// Adapted from chenyuhao0628/legion-y700-gen4-macos @ 63bb0b66, patch 05, drivers/soc/power/EldenChargeLimit.h
// Copyright (c) 2026 chenyuhao0628 and contributors. See ../LICENSES/legion-y700-gen4-macos.txt.
// Clean-room Lenovo TB322FC (elden) charge-limit & bypass state machine over standard
// Qualcomm BATTMGR PBM_OP_BATTERY_SET (0x31) prop=10 (BATT_CHG_CTRL_LIM, uA).
//
// Hard safety invariants:
//   - NEVER touches OPlus vendor opcodes, USB SETs, or ErhaiPump (SC8547A stays permanently banned).
//   - NEVER emits Lenovo OEM 0x61 SETs (stays refused in BatteryBattmgr.c & BatteryWire.h).
//   - ONLY ever emits {opcode=0x31, property=10, value in {0, 13000000}} for host charge control, OR
//     {opcode=0x31, property=24, value=0} (standard BATT_CHG_CTRL_EN disable) on an explicit one-shot
//     user action in Stock mode when hardware readback proves 0x30 prop=24 is latched != 0.
//   - Never request a higher FCC than the known TB322FC ceiling. ADSP retains JEITA policy.
//   - Forces restore to 13000000 uA on stop/reboot/poweroff, PMIC-GLINK disconnect/reconnect,
//     return to Stock mode, or emergency low SOC (<= 10.00%).
//   - A normal cold boot in Stock mode does not change the firmware limit.
#pragma once
#include <stdint.h>
#include "BatteryBattmgr.h"
#include "ChargeModel.h"

namespace erhaipower {

constexpr uint32_t kEldenFccStockUA = 13000000u;
constexpr uint32_t kEldenFccHoldUA = 0u;
constexpr uint32_t kEldenBattChgCtrlDisable = 0u;     // 0x31 prop=24 = 0 disables latched FW charge-control
constexpr uint32_t kEldenEmergencySocCenti = 1000u;   // 10.00% hard floor: always allow charging
constexpr uint32_t kEldenDefaultHysteresisCenti = 400u; // 4.00% band (e.g., 76-80%)
constexpr int32_t kEldenOverTempHoldCentiC = 4500;    // 45.00 C host-side secondary thermal hold (backs ADSP JEITA)
constexpr int32_t kEldenOverTempResumeCentiC = 4200;  // 42.00 C release hysteresis
constexpr uint64_t kEldenWriteCooldownMs = 10000u;
constexpr uint32_t kEldenChargeWriteTag = 0x454c444eu;    // "ELDN"
constexpr uint32_t kEldenFwCtrlClearWriteTag = 0x454c4657u; // "ELFW"

enum class EldenChargeMode : uint8_t {
    Stock = 0,       // Stock charging (or custom AppleSMC CHLS / erhai-charge-limit 55..99%)
    Bypass = 1,      // Hold battery net current ~0 mA while on external power (> 10% SOC)
    Limit80 = 2,     // 76-80% hysteresis band
    Window4060 = 3,  // 40-60% plugged storage band
};

inline bool validEldenChargeMode(uint64_t raw) {
    return raw <= uint64_t(EldenChargeMode::Window4060);
}

inline const char *eldenChargeModeName(EldenChargeMode mode) {
    switch (mode) {
    case EldenChargeMode::Stock: return "stock";
    case EldenChargeMode::Bypass: return "bypass";
    case EldenChargeMode::Limit80: return "limit80";
    case EldenChargeMode::Window4060: return "window4060";
    default: return "stock";
    }
}

struct EldenChargeInput {
    bool enabled = false;           // boot-arg elden-charge-ctrl=1
    bool ready = false;             // PMIC-GLINK channel & charger PD ready
    bool stopping = false;          // stop() / system poweroff / restart
    bool telemetryValid = false;    // SOC & voltage valid in latest cycle
    bool online = false;            // long-edge or short-edge external power online
    uint32_t socCenti = 0;          // 0..10000 (hundredths of a percent)
    int32_t tempCentiC = 2500;      // hundredths of a degree C
    EldenChargeMode mode = EldenChargeMode::Stock;
    unsigned smcLimit = 0;          // 0, 55..100 from AppleSMC CHLS / erhai-charge-limit
    bool hasBattCtrlEn = false;     // 0x30 prop=24 readback valid
    uint32_t battCtrlEn = 0;        // 0x30 prop=24 value (1 = firmware charge-control latched)
    bool clearFwCtrlRequested = false; // explicit one-shot user request (never set at boot)
};

struct EldenChargeWrite {
    bool valid = false;
    uint32_t opcode = 0;
    uint32_t property = 0;
    uint32_t value = 0;
    uint32_t tag = kEldenChargeWriteTag;
};

struct EldenChargeControlRequest {
    bool hasMode = false, modeNumber = false;
    uint64_t modeValue = 0;
    bool hasLimit = false, limitNumber = false;
    uint64_t limitValue = 0;
    bool hasClearFwCtrl = false, clearFwCtrlNumber = false;
    uint64_t clearFwCtrlValue = 0;  // Must be 1 (explicit one-shot clear of 0x31 prop=24)
    bool hasSuspend = false;        // Always rejected on elden (no OPlus input-suspend)
};

enum class EldenControlAnswer : uint8_t { Apply, BadArgument, NotPrivileged, Unsupported };

inline EldenControlAnswer judgeEldenControls(const EldenChargeControlRequest &r, bool ctrlEnabled, bool privileged) {
    if (!ctrlEnabled || r.hasSuspend) return EldenControlAnswer::Unsupported;
    if (r.hasLimit || r.hasMode == r.hasClearFwCtrl) return EldenControlAnswer::BadArgument;
    if (!privileged) return EldenControlAnswer::NotPrivileged;
    if (r.hasMode && (!r.modeNumber || !validEldenChargeMode(r.modeValue)))
        return EldenControlAnswer::BadArgument;
    if (r.hasClearFwCtrl && (!r.clearFwCtrlNumber || r.clearFwCtrlValue != 1u))
        return EldenControlAnswer::BadArgument;
    return EldenControlAnswer::Apply;
}

struct EldenChargeLimit {
    bool held = false;              // Combined hold state (modeHeld || thermalHeld)
    bool modeHeld = false;          // SOC/mode hysteresis state
    bool thermalHeld = false;       // Thermal hysteresis state (battery >= 45.00 C)
    bool dirty = false;             // True whenever FCC=0 was sent or may be active in ADSP
    bool restorePending = false;    // Sticky restore request after transport reset
    bool inFlight = false;
    uint32_t pendingProperty = PbmPropChargeControlLimit;
    uint32_t pendingValue = kEldenFccStockUA;
    uint32_t appliedFccUA = kEldenFccStockUA;
    uint32_t targetFccUA = kEldenFccStockUA;
    uint32_t effectiveLimitPct = 0;
    uint64_t backoffUntilMs = 0;
    uint32_t writesSent = 0;
    uint32_t writesOk = 0;
    uint32_t writesFailed = 0;
    int32_t lastResult = 0;
    uint32_t fwClearWritesSent = 0;
    uint32_t fwClearWritesOk = 0;
    uint32_t fwClearWritesFailed = 0;
    int32_t fwClearLastResult = 0;
    EldenChargeMode lastMode = EldenChargeMode::Stock;

    bool isHeld() const { return held && dirty && appliedFccUA == kEldenFccHoldUA; }
    bool needsRestore() const {
        return dirty || restorePending ||
               (inFlight && pendingProperty == PbmPropChargeControlLimit && pendingValue == kEldenFccHoldUA);
    }

    // Called on PMIC-GLINK link drop or charger PD restart.
    // Never silently re-latches Bypass across a broken transport; arms restore if dirty.
    void onTransportReset(bool /*newPd*/) {
        if (inFlight && pendingProperty == PbmPropChargeControlLimit && pendingValue == kEldenFccHoldUA)
            dirty = true;
        inFlight = false;
        pendingProperty = PbmPropChargeControlLimit;
        backoffUntilMs = 0;
        if (dirty) restorePending = true;
        held = false;
        modeHeld = false;
        thermalHeld = false;
    }

    // Returns true when Bypass should be cleared back to Stock on transport reset.
    static EldenChargeMode modeAfterTransportReset(EldenChargeMode current) {
        return current == EldenChargeMode::Bypass ? EldenChargeMode::Stock : current;
    }

    // Host-side secondary over-temperature guard (45.00 C hold / 42.00 C release); zero effect at normal temp.
    bool evaluateThermalHold(const EldenChargeInput &in) const {
        if (!in.enabled || in.stopping || restorePending) return false;
        if (!in.telemetryValid || !in.online || in.socCenti > 10000u || in.socCenti <= kEldenEmergencySocCenti)
            return false;
        if (in.tempCentiC >= kEldenOverTempHoldCentiC) return true;
        if (in.tempCentiC <= kEldenOverTempResumeCentiC) return false;
        return thermalHeld;
    }

    bool evaluateModeHold(const EldenChargeInput &in, uint32_t &outLimitPct) const {
        outLimitPct = 0;
        if (!in.enabled || in.stopping || restorePending) return false;
        if (!in.telemetryValid || in.socCenti > 10000u) return false;
        if (in.socCenti <= kEldenEmergencySocCenti) return false;

        bool modeHold = false;
        switch (in.mode) {
        case EldenChargeMode::Bypass:
            outLimitPct = 0;
            modeHold = in.online;
            break;
        case EldenChargeMode::Limit80:
            outLimitPct = 80u;
            if (!in.online) modeHold = false;
            else if (in.socCenti >= 8000u) modeHold = true;
            else if (in.socCenti <= 7600u) modeHold = false;
            else modeHold = modeHeld;
            break;
        case EldenChargeMode::Window4060:
            outLimitPct = 60u;
            if (!in.online) modeHold = false;
            else if (in.socCenti >= 6000u) modeHold = true;
            else if (in.socCenti <= 4000u) modeHold = false;
            else modeHold = modeHeld;
            break;
        case EldenChargeMode::Stock:
        default:
            if (in.smcLimit >= ChargeModel::kLimitMin && in.smcLimit < ChargeModel::kLimitMax) {
                outLimitPct = in.smcLimit;
                if (!in.online) modeHold = false;
                else {
                    const uint32_t hi = in.smcLimit * 100u;
                    const uint32_t lo = hi > kEldenDefaultHysteresisCenti ? hi - kEldenDefaultHysteresisCenti : 0u;
                    if (in.socCenti >= hi) modeHold = true;
                    else if (in.socCenti <= lo) modeHold = false;
                    else modeHold = modeHeld;
                }
            }
            break;
        }
        return modeHold;
    }

    // Compute desired hold state (true -> FCC=0, false -> FCC=13000000) without mutating wire state.
    bool evaluateHold(const EldenChargeInput &in, uint32_t &outLimitPct) const {
        return evaluateModeHold(in, outLimitPct) || evaluateThermalHold(in);
    }

    EldenChargeWrite decide(const EldenChargeInput &in, uint64_t nowMs) {
        EldenChargeWrite w = {};
        if (!in.enabled || !in.ready || in.mode != lastMode) {
            if (in.mode != lastMode) {
                // A new mode never inherits the SOC latch of the previous mode.
                modeHeld = false;
                backoffUntilMs = 0;
                lastMode = in.mode;
            }
        }
        if (!in.enabled || !in.ready || in.stopping) {
            // If stopping and dirty, we MUST still emit the restore write while channel is ready!
            if (in.enabled && in.ready && in.stopping && !inFlight && (dirty || restorePending)) {
                return emitWrite(kEldenFccStockUA);
            }
            if (!in.enabled) {
                held = false;
                modeHeld = false;
                thermalHeld = false;
                targetFccUA = kEldenFccStockUA;
                effectiveLimitPct = 0;
            }
            return w;
        }
        if (inFlight) return w;

        if (restorePending) {
            if (nowMs < backoffUntilMs) return w;
            targetFccUA = kEldenFccStockUA;
            held = false;
            modeHeld = false;
            thermalHeld = false;
            return emitWrite(kEldenFccStockUA);
        }

        uint32_t limPct = 0;
        const bool wantMode = evaluateModeHold(in, limPct);
        const bool wantThermal = evaluateThermalHold(in);
        const bool wantHold = wantMode || wantThermal;
        effectiveLimitPct = limPct;
        modeHeld = wantMode;
        thermalHeld = wantThermal;
        held = wantHold;
        targetFccUA = wantHold ? kEldenFccHoldUA : kEldenFccStockUA;

        if (wantHold) {
            if (dirty && appliedFccUA == kEldenFccHoldUA) return w;
            if (nowMs < backoffUntilMs) return w;
            return emitWrite(kEldenFccHoldUA);
        } else {
            // Restore dirty FCC=0 back to 13 A before considering any optional FW clear.
            if (dirty) {
                if (nowMs < backoffUntilMs) return w;
                return emitWrite(kEldenFccStockUA);
            }
            // Option 2A: explicit one-shot clear of latched standard BATTMGR 0x30/0x31 prop=24
            // in unrestricted Stock mode ONLY (never automatic at boot, never during thermal hold/stop).
            if (in.clearFwCtrlRequested && in.online && in.socCenti > kEldenEmergencySocCenti &&
                in.socCenti <= 10000u && in.tempCentiC > 0 && in.tempCentiC <= kEldenOverTempResumeCentiC &&
                in.mode == EldenChargeMode::Stock &&
                effectiveLimitPct == 0u &&
                !thermalHeld &&
                in.telemetryValid &&
                in.hasBattCtrlEn && in.battCtrlEn == 1u) {
                if (nowMs < backoffUntilMs) return w;
                return emitFwCtrlClear();
            }
            // Zero writes in Stock when never dirtied and no explicit clear is pending.
            return w;
        }
    }

    void onSendFailed(uint64_t nowMs) {
        if (!inFlight) return;
        const uint32_t prop = pendingProperty;
        inFlight = false;
        pendingProperty = PbmPropChargeControlLimit;
        if (prop == PbmPropBattChgCtrlEn) {
            ++fwClearWritesFailed;
            fwClearLastResult = -1;
        } else {
            ++writesFailed;
            lastResult = -1;
        }
        backoffUntilMs = nowMs + kEldenWriteCooldownMs;
    }

    void onAck(int32_t result, uint64_t nowMs) {
        if (!inFlight) return;
        const uint32_t prop = pendingProperty;
        inFlight = false;
        pendingProperty = PbmPropChargeControlLimit;
        if (prop == PbmPropBattChgCtrlEn) {
            fwClearLastResult = result;
            if (result == 0) {
                ++fwClearWritesOk;
                backoffUntilMs = 0;
            } else {
                ++fwClearWritesFailed;
                backoffUntilMs = nowMs + kEldenWriteCooldownMs;
            }
            return;
        }
        lastResult = result;
        if (result == 0) {
            ++writesOk;
            appliedFccUA = pendingValue;
            if (pendingValue == kEldenFccHoldUA) {
                dirty = true;
            } else {
                dirty = false;
                restorePending = false;
            }
            backoffUntilMs = 0;
        } else {
            ++writesFailed;
            // Conservative: if a Hold write timed out or errored, it may still have taken effect in ADSP.
            if (pendingValue == kEldenFccHoldUA) dirty = true;
            backoffUntilMs = nowMs + kEldenWriteCooldownMs;
        }
    }

private:
    EldenChargeWrite emitWrite(uint32_t fccUA) {
        EldenChargeWrite w = {};
        const uint32_t safeVal = (fccUA == kEldenFccHoldUA) ? kEldenFccHoldUA : kEldenFccStockUA;
        w.valid = true;
        w.opcode = PBM_OP_BATTERY_SET;
        w.property = PbmPropChargeControlLimit;
        w.value = safeVal;
        w.tag = kEldenChargeWriteTag;
        inFlight = true;
        pendingProperty = PbmPropChargeControlLimit;
        pendingValue = safeVal;
        if (safeVal == kEldenFccHoldUA) dirty = true;
        ++writesSent;
        return w;
    }

    EldenChargeWrite emitFwCtrlClear() {
        EldenChargeWrite w = {};
        w.valid = true;
        w.opcode = PBM_OP_BATTERY_SET;
        w.property = PbmPropBattChgCtrlEn;
        w.value = kEldenBattChgCtrlDisable;
        w.tag = kEldenFwCtrlClearWriteTag;
        inFlight = true;
        pendingProperty = PbmPropBattChgCtrlEn;
        pendingValue = kEldenBattChgCtrlDisable;
        ++fwClearWritesSent;
        return w;
    }
};

// Read-only decoder for TB322FC autonomous firmware charge-protection state:
//   - Lenovo/Huaqin OEM GET (0x60) prop=28 (charging_enable), prop=29 (normal window), prop=30 (EU window)
//     where window encoding is enabled*100000 + low*1000 + high (e.g., 176080 = ON 76-80%, 095100 = OFF).
//   - Standard Qualcomm BATTMGR GET (0x30) prop=24 (BATT_CHG_CTRL_EN), prop=25 (START_THR), prop=26 (END_THR).
// On TB322FC ADSP, GET 0x60 prop=28 reports effective charging permission (0 whenever an active window holds
// charging off at or above its start threshold). Active windows are therefore evaluated before falling back to
// LenovoManualInhibit so prop=28 == 0 inside/above a band preserves the window source and endPct.
struct EldenLenovoWindow {
    bool valid = false;
    bool enabled = false;
    uint32_t startPct = 0;
    uint32_t endPct = 0;
};

inline EldenLenovoWindow decodeLenovoProtectionWindow(uint32_t raw) {
    EldenLenovoWindow w;
    const uint32_t en = raw / 100000u;
    const uint32_t lo = (raw / 1000u) % 100u;
    const uint32_t hi = raw % 1000u;
    if (en > 1u || hi > 100u) return w;
    if (en ? (lo >= hi) : (lo > hi)) return w;
    w.valid = true;
    w.enabled = (en == 1u);
    w.startPct = lo;
    w.endPct = hi;
    return w;
}

enum class EldenFirmwareProtectionSource : uint8_t {
    None = 0,
    LenovoManualInhibit = 1,
    LenovoNormalWindow = 2,
    LenovoEuWindow = 3,
    BattmgrChargeCtrl = 4,
};

inline const char *eldenFirmwareProtectionSourceName(EldenFirmwareProtectionSource src) {
    switch (src) {
    case EldenFirmwareProtectionSource::LenovoManualInhibit: return "lenovo-inhibit";
    case EldenFirmwareProtectionSource::LenovoNormalWindow: return "lenovo-window";
    case EldenFirmwareProtectionSource::LenovoEuWindow: return "lenovo-eu";
    case EldenFirmwareProtectionSource::BattmgrChargeCtrl: return "battmgr-ctrl";
    case EldenFirmwareProtectionSource::None:
    default: return "none";
    }
}

struct EldenFirmwareProtectionInput {
    bool online = false;
    bool hostHeld = false;          // EldenChargeLimit::isHeld() (0x31 prop=10 = 0)
    bool batteryFull = false;       // BatteryStatus == 4 (FULL) or pack naturally full
    uint32_t socCenti = 0;          // 0..10000 (ADSP compares truncated integer %)
    int64_t netCurrentUA = 0;       // positive = charging, <= 0 = not charging
    uint32_t chargeType = 0;        // 1 = POWER_SUPPLY_CHARGE_TYPE_NONE
    bool hasBattCtrlEn = false;
    uint32_t battCtrlEn = 0;
    bool hasBattCtrlStart = false;
    uint32_t battCtrlStart = 0;
    bool hasBattCtrlEnd = false;
    uint32_t battCtrlEnd = 0;
    bool hasLenovoChgEn = false;
    uint32_t lenovoChgEn = 1;
    bool hasLenovoNormal = false;
    uint32_t lenovoNormalRaw = 0;
    bool hasLenovoEu = false;
    uint32_t lenovoEuRaw = 0;
};

struct EldenFirmwareProtectionState {
    bool configured = false;        // Firmware protection switch/window is armed in ADSP/gauge
    bool held = false;              // Firmware protection is actively holding charging off right now
    uint32_t startPct = 0;
    uint32_t endPct = 0;
    EldenFirmwareProtectionSource source = EldenFirmwareProtectionSource::None;
};

inline EldenFirmwareProtectionState evaluateFirmwareProtection(const EldenFirmwareProtectionInput &in) {
    EldenFirmwareProtectionState st;
    const bool socValid = in.socCenti <= 10000u;
    const uint32_t socPct = socValid ? (in.socCenti / 100u) : 0u;
    const bool fullNow = in.batteryFull || (socValid && socPct >= 100u);
    const bool notChargingNow = in.online && !in.hostHeld && !fullNow && in.netCurrentUA <= 0 &&
                                (in.chargeType == 1u || in.chargeType == 0u);
    const bool lenovoInhibited = in.hasLenovoChgEn && in.lenovoChgEn == 0u && !fullNow;

    // 1. Lenovo normal protection window (0x60 prop=29).
    if (in.hasLenovoNormal) {
        const EldenLenovoWindow w = decodeLenovoProtectionWindow(in.lenovoNormalRaw);
        if (w.valid && w.enabled && w.endPct < 100u) {
            if (lenovoInhibited && socValid && socPct < w.startPct) {
                st.configured = true;
                st.source = EldenFirmwareProtectionSource::LenovoManualInhibit;
                st.held = notChargingNow;
                return st;
            }
            st.configured = true;
            st.startPct = w.startPct;
            st.endPct = w.endPct;
            st.source = EldenFirmwareProtectionSource::LenovoNormalWindow;
            st.held = notChargingNow && socValid && socPct >= w.startPct;
            return st;
        }
    }

    // 2. Lenovo EU protection window (0x60 prop=30).
    if (in.hasLenovoEu) {
        const EldenLenovoWindow w = decodeLenovoProtectionWindow(in.lenovoEuRaw);
        if (w.valid && w.enabled && w.endPct < 100u) {
            if (lenovoInhibited && socValid && socPct < w.startPct) {
                st.configured = true;
                st.source = EldenFirmwareProtectionSource::LenovoManualInhibit;
                st.held = notChargingNow;
                return st;
            }
            st.configured = true;
            st.startPct = w.startPct;
            st.endPct = w.endPct;
            st.source = EldenFirmwareProtectionSource::LenovoEuWindow;
            st.held = notChargingNow && socValid && socPct >= w.startPct;
            return st;
        }
    }

    // 3. Standard Qualcomm BATTMGR charge-control switch (0x30 prop=24..26).
    if (in.hasBattCtrlEn && in.battCtrlEn == 1u && in.hasBattCtrlEnd &&
        in.battCtrlEnd >= ChargeModel::kLimitMin && in.battCtrlEnd < ChargeModel::kLimitMax) {
        const uint32_t endPct = in.battCtrlEnd;
        const uint32_t startPct = (in.hasBattCtrlStart && in.battCtrlStart < endPct)
                                      ? in.battCtrlStart
                                      : (endPct > 5u ? endPct - 5u : 0u);
        if (lenovoInhibited && socValid && socPct < startPct) {
            st.configured = true;
            st.source = EldenFirmwareProtectionSource::LenovoManualInhibit;
            st.held = notChargingNow;
            return st;
        }
        st.configured = true;
        st.startPct = startPct;
        st.endPct = endPct;
        st.source = EldenFirmwareProtectionSource::BattmgrChargeCtrl;
        st.held = notChargingNow && socValid && socPct >= startPct;
        return st;
    }

    // 4. Standalone Lenovo manual inhibit (0x60 prop=28 == 0) with no window armed and pack not full.
    if (lenovoInhibited) {
        st.configured = true;
        st.source = EldenFirmwareProtectionSource::LenovoManualInhibit;
        st.held = notChargingNow;
        return st;
    }

    return st;
}

} // namespace erhaipower
