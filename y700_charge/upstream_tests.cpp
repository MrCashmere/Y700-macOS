// SPDX-License-Identifier: BSD-2-Clause-Patent
// Adapted from chenyuhao0628/legion-y700-gen4-macos @ 63bb0b66, patch 05, drivers/soc/power/tests/elden_charge_limit.cpp
// Copyright (c) 2026 chenyuhao0628 and contributors. See ../LICENSES/legion-y700-gen4-macos.txt.
// Host unit tests for Lenovo TB322FC EldenChargeLimit (0x31 prop=10) state machine.
// Run with test.py against the staged TB322FC headers.
#include "EldenChargeLimit.h"
#include <assert.h>
#include <stdio.h>
using namespace erhaipower;

static EldenChargeInput baseIn() {
    EldenChargeInput in;
    in.enabled = true;
    in.ready = true;
    in.telemetryValid = true;
    in.online = true;
    in.socCenti = 5000;
    in.mode = EldenChargeMode::Stock;
    return in;
}

static void assertWireSafe(const EldenChargeWrite &w) {
    assert(w.valid);
    assert(w.opcode == PBM_OP_BATTERY_SET);
    assert(w.opcode == 0x31u);
    assert(w.property == PbmPropChargeControlLimit);
    assert(w.property == 10u);
    assert(w.value == kEldenFccHoldUA || w.value == kEldenFccStockUA);
}

int main() {
    // 1. Disabled / Stock never emits any SET writes.
    {
        EldenChargeLimit ctrl;
        EldenChargeInput in = baseIn();
        in.enabled = false;
        in.mode = EldenChargeMode::Bypass;
        assert(!ctrl.decide(in, 1000).valid);
        assert(ctrl.writesSent == 0 && !ctrl.dirty);

        in.enabled = true;
        in.mode = EldenChargeMode::Stock;
        in.socCenti = 9700;
        assert(!ctrl.decide(in, 2000).valid);
        assert(ctrl.writesSent == 0 && !ctrl.dirty && !ctrl.isHeld());
    }

    // 2. Limit80 hysteresis: >=80% holds (0 uA), 77% stays held, <=76% resumes (13000000 uA), 78% stays charging.
    {
        EldenChargeLimit ctrl;
        EldenChargeInput in = baseIn();
        in.mode = EldenChargeMode::Limit80;

        in.socCenti = 7999;
        assert(!ctrl.decide(in, 1000).valid);
        assert(!ctrl.isHeld());

        in.socCenti = 8000;
        auto w = ctrl.decide(in, 2000);
        assertWireSafe(w);
        assert(w.value == kEldenFccHoldUA);
        ctrl.onAck(0, 2050);
        assert(ctrl.isHeld() && ctrl.dirty && ctrl.effectiveLimitPct == 80u);

        // Inside band (77%) stays held with zero extra writes
        in.socCenti = 7700;
        assert(!ctrl.decide(in, 3000).valid);
        assert(ctrl.isHeld());

        // Dropping to <=76% restores 13000000 uA
        in.socCenti = 7600;
        w = ctrl.decide(in, 4000);
        assertWireSafe(w);
        assert(w.value == kEldenFccStockUA);
        ctrl.onAck(0, 4050);
        assert(!ctrl.isHeld() && !ctrl.dirty);

        // Rising back to 78% stays charging (zero writes)
        in.socCenti = 7800;
        assert(!ctrl.decide(in, 5000).valid);
        assert(!ctrl.isHeld());
    }

    // 3. Window4060 hysteresis: >=60% holds, 50% stays held, <=40% resumes.
    {
        EldenChargeLimit ctrl;
        EldenChargeInput in = baseIn();
        in.mode = EldenChargeMode::Window4060;

        in.socCenti = 6000;
        auto w = ctrl.decide(in, 1000);
        assertWireSafe(w);
        assert(w.value == 0u);
        ctrl.onAck(0, 1050);
        assert(ctrl.isHeld() && ctrl.effectiveLimitPct == 60u);

        in.socCenti = 4100;
        assert(!ctrl.decide(in, 2000).valid);
        assert(ctrl.isHeld());

        in.socCenti = 4000;
        w = ctrl.decide(in, 3000);
        assertWireSafe(w);
        assert(w.value == kEldenFccStockUA);
        ctrl.onAck(0, 3050);
        assert(!ctrl.isHeld() && !ctrl.dirty);
    }

    // 4. Bypass mode + emergency 10% SOC floor + unplug release.
    {
        EldenChargeLimit ctrl;
        EldenChargeInput in = baseIn();
        in.mode = EldenChargeMode::Bypass;
        in.socCenti = 5000;

        auto w = ctrl.decide(in, 1000);
        assertWireSafe(w);
        assert(w.value == 0u);
        ctrl.onAck(0, 1050);
        assert(ctrl.isHeld());

        // Emergency low SOC (<= 10.00%) forces release to 13000000 uA even in Bypass!
        in.socCenti = 1000;
        w = ctrl.decide(in, 2000);
        assertWireSafe(w);
        assert(w.value == kEldenFccStockUA);
        ctrl.onAck(0, 2050);
        assert(!ctrl.isHeld() && !ctrl.dirty);

        // Re-engage bypass at 50%, then unplug -> restores 13000000 uA
        in.socCenti = 5000;
        w = ctrl.decide(in, 3000);
        assert(w.valid && w.value == 0u);
        ctrl.onAck(0, 3050);
        in.online = false;
        w = ctrl.decide(in, 4000);
        assertWireSafe(w);
        assert(w.value == kEldenFccStockUA);
        ctrl.onAck(0, 4050);
        assert(!ctrl.dirty);
    }

    // 5. Native AppleSMC CHLS / erhai-charge-limit (e.g. 85%) works in Stock mode.
    {
        EldenChargeLimit ctrl;
        EldenChargeInput in = baseIn();
        in.mode = EldenChargeMode::Stock;
        in.smcLimit = 85;
        in.socCenti = 8500;
        auto w = ctrl.decide(in, 1000);
        assertWireSafe(w);
        assert(w.value == 0u);
        ctrl.onAck(0, 1050);
        assert(ctrl.isHeld() && ctrl.effectiveLimitPct == 85u);

        in.socCenti = 8100; // 85 - 4 = 81
        w = ctrl.decide(in, 2000);
        assertWireSafe(w);
        assert(w.value == kEldenFccStockUA);
        ctrl.onAck(0, 2050);
        assert(!ctrl.isHeld() && !ctrl.dirty);
    }

    // 6. Stop / Reboot / Poweroff forces restore to 13000000 uA even while SOC=95% in Bypass.
    {
        EldenChargeLimit ctrl;
        EldenChargeInput in = baseIn();
        in.mode = EldenChargeMode::Bypass;
        in.socCenti = 9500;
        auto w = ctrl.decide(in, 1000);
        assert(w.valid && w.value == 0u);
        ctrl.onAck(0, 1050);
        assert(ctrl.needsRestore());

        in.stopping = true;
        w = ctrl.decide(in, 2000);
        assertWireSafe(w);
        assert(w.value == kEldenFccStockUA);
        ctrl.onAck(0, 2020);
        assert(!ctrl.needsRestore() && !ctrl.dirty);
    }

    // 7. PMIC-GLINK disconnect/reconnect clears Bypass->Stock and forces 13000000 uA restore.
    {
        EldenChargeLimit ctrl;
        EldenChargeInput in = baseIn();
        in.mode = EldenChargeMode::Bypass;
        in.socCenti = 9000;
        auto w = ctrl.decide(in, 1000);
        assert(w.valid && w.value == 0u);
        // Simulate transport drop while SET=0 is in flight!
        ctrl.onTransportReset(false);
        in.mode = EldenChargeLimit::modeAfterTransportReset(in.mode);
        assert(in.mode == EldenChargeMode::Stock);
        assert(ctrl.needsRestore() && ctrl.restorePending);

        // Link comes back up -> MUST emit 13000000 uA immediately
        w = ctrl.decide(in, 2000);
        assertWireSafe(w);
        assert(w.value == kEldenFccStockUA);
        ctrl.onAck(0, 2050);
        assert(!ctrl.needsRestore() && !ctrl.restorePending && !ctrl.dirty);
    }

    // 8. Error / timeout backoff prevents tight-looping GLINK.
    {
        EldenChargeLimit ctrl;
        EldenChargeInput in = baseIn();
        in.mode = EldenChargeMode::Limit80;
        in.socCenti = 8500;
        auto w = ctrl.decide(in, 1000);
        assert(w.valid && w.value == 0u);
        ctrl.onAck(-60, 3500); // timeout
        assert(ctrl.writesFailed == 1 && ctrl.dirty);
        assert(!ctrl.decide(in, 5000).valid); // inside 10s cooldown
        w = ctrl.decide(in, 13600);           // past cooldown -> retries
        assertWireSafe(w);
    }

    // 9. Control privilege & input-suspend rejection.
    {
        EldenChargeControlRequest r;
        r.hasMode = r.modeNumber = true; r.modeValue = 2;
        assert(judgeEldenControls(r, false, true) == EldenControlAnswer::Unsupported);
        assert(judgeEldenControls(r, true, false) == EldenControlAnswer::NotPrivileged);
        assert(judgeEldenControls(r, true, true) == EldenControlAnswer::Apply);
        r.modeValue = 9;
        assert(judgeEldenControls(r, true, true) == EldenControlAnswer::BadArgument);
        r.modeValue = 2; r.hasSuspend = true;
        assert(judgeEldenControls(r, true, true) == EldenControlAnswer::Unsupported);
    }

    // 10. Over-temperature secondary protection (45.00 C hold / 42.00 C hysteresis release) + emergency SOC override.
    {
        EldenChargeLimit ctrl;
        EldenChargeInput in = baseIn();
        in.mode = EldenChargeMode::Stock;
        in.socCenti = 5000;
        in.tempCentiC = 4499;
        assert(!ctrl.decide(in, 1000).valid && !ctrl.thermalHeld);

        // Hits 45.00 C while plugged -> emits FCC=0 hold
        in.tempCentiC = 4500;
        auto w = ctrl.decide(in, 2000);
        assertWireSafe(w);
        assert(w.value == 0u);
        ctrl.onAck(0, 2050);
        assert(ctrl.isHeld() && ctrl.thermalHeld);

        // 43.50 C inside hysteresis band -> stays held
        in.tempCentiC = 4350;
        assert(!ctrl.decide(in, 3000).valid && ctrl.isHeld() && ctrl.thermalHeld);

        // Cools to 42.00 C -> restores 13000000 uA
        in.tempCentiC = 4200;
        w = ctrl.decide(in, 4000);
        assertWireSafe(w);
        assert(w.value == kEldenFccStockUA);
        ctrl.onAck(0, 4050);
        assert(!ctrl.isHeld() && !ctrl.thermalHeld && !ctrl.dirty);

        // Limit80 at 78% (inside SOC hysteresis band) heated to 46 C then cooled to 41 C must release cleanly!
        in.mode = EldenChargeMode::Limit80;
        in.socCenti = 7800;
        in.tempCentiC = 4600;
        w = ctrl.decide(in, 5000);
        assertWireSafe(w);
        assert(w.value == 0u);
        ctrl.onAck(0, 5050);
        assert(ctrl.thermalHeld);

        in.tempCentiC = 4100;
        w = ctrl.decide(in, 6000);
        assertWireSafe(w);
        assert(w.value == kEldenFccStockUA);
        ctrl.onAck(0, 6050);
        assert(!ctrl.isHeld() && !ctrl.thermalHeld);

        // Emergency low SOC (<= 10%) overrides thermal hold back to ADSP JEITA
        in.tempCentiC = 4700;
        in.socCenti = 5000;
        w = ctrl.decide(in, 7000);
        assert(w.valid && w.value == 0u);
        ctrl.onAck(0, 7050);
        in.socCenti = 1000;
        w = ctrl.decide(in, 8000);
        assertWireSafe(w);
        assert(w.value == kEldenFccStockUA);
        ctrl.onAck(0, 8050);
        assert(!ctrl.isHeld() && !ctrl.thermalHeld);
    }

    // 11. TB322FC Lenovo protection window decoding (en*100000 + low*1000 + high).
    {
        auto off = decodeLenovoProtectionWindow(95100u);
        assert(off.valid && !off.enabled && off.startPct == 95u && off.endPct == 100u);

        auto lim80 = decodeLenovoProtectionWindow(176080u);
        assert(lim80.valid && lim80.enabled && lim80.startPct == 76u && lim80.endPct == 80u);

        auto w4060 = decodeLenovoProtectionWindow(140060u);
        assert(w4060.valid && w4060.enabled && w4060.startPct == 40u && w4060.endPct == 60u);

        // Invalid encodings rejected
        assert(!decodeLenovoProtectionWindow(276080u).valid); // en=2
        assert(!decodeLenovoProtectionWindow(180080u).valid); // enabled with low==high
        assert(!decodeLenovoProtectionWindow(185080u).valid); // enabled with low>high
        assert(!decodeLenovoProtectionWindow(176105u).valid); // high>100
        assert(!decodeLenovoProtectionWindow(99090u).valid);  // disabled with low>high
    }

    // 12. Autonomous TB322FC firmware protection evaluation (matches live #38/#40/#44 signature).
    {
        // Real TB322FC hardware case: Lenovo 76-80% normal window holding at 79% reports BOTH
        // prop=29=176080 AND prop=28=0 (effective charging permission), ChargeType=1 (NONE), net=0 mA.
        // Must classify as LenovoNormalWindow (endPct=80, held=true), NOT LenovoManualInhibit!
        EldenFirmwareProtectionInput fi;
        fi.online = true;
        fi.socCenti = 7900u;
        fi.netCurrentUA = 0;
        fi.chargeType = 1u;
        fi.hasLenovoChgEn = true; fi.lenovoChgEn = 0u;
        fi.hasLenovoNormal = true; fi.lenovoNormalRaw = 176080u;
        auto st = evaluateFirmwareProtection(fi);
        assert(st.configured && st.held);
        assert(st.source == EldenFirmwareProtectionSource::LenovoNormalWindow);
        assert(st.startPct == 76u && st.endPct == 80u);

        // Same normal window with prop=28=0 BELOW start threshold (50% < 76%) -> LenovoManualInhibit!
        fi.socCenti = 5000u;
        st = evaluateFirmwareProtection(fi);
        assert(st.configured && st.held);
        assert(st.source == EldenFirmwareProtectionSource::LenovoManualInhibit);
        assert(st.startPct == 0u && st.endPct == 0u);

        // While actively charging up to 80% (79%, +1500 mA, ChargeType=3 FAST, prop=28=1): configured=true, held=false!
        fi.socCenti = 7900u;
        fi.lenovoChgEn = 1u;
        fi.netCurrentUA = 1500000;
        fi.chargeType = 3u;
        st = evaluateFirmwareProtection(fi);
        assert(st.configured && !st.held && st.endPct == 80u);
        assert(st.source == EldenFirmwareProtectionSource::LenovoNormalWindow);

        // Below start threshold (72%, not charging, prop=28=1): configured=true, held=false
        fi.socCenti = 7200u;
        fi.netCurrentUA = 0;
        fi.chargeType = 1u;
        st = evaluateFirmwareProtection(fi);
        assert(st.configured && !st.held && st.source == EldenFirmwareProtectionSource::LenovoNormalWindow);

        // Host EldenChargeLimit holding takes visual precedence (fwProt.held=false so UI doesn't mislabel)
        fi.socCenti = 7900u;
        fi.lenovoChgEn = 0u;
        fi.hostHeld = true;
        st = evaluateFirmwareProtection(fi);
        assert(st.configured && !st.held && st.source == EldenFirmwareProtectionSource::LenovoNormalWindow);
        fi.hostHeld = false;

        // Normal window disabled (095100), EU window enabled (175080) with prop=28=0 at 79% -> EU window holds
        fi.lenovoNormalRaw = 95100u;
        fi.hasLenovoEu = true; fi.lenovoEuRaw = 175080u;
        fi.socCenti = 7900u;
        st = evaluateFirmwareProtection(fi);
        assert(st.configured && st.held);
        assert(st.source == EldenFirmwareProtectionSource::LenovoEuWindow);
        assert(st.startPct == 75u && st.endPct == 80u);

        // Same EU window with prop=28=0 at 50% (< 75%) -> LenovoManualInhibit
        fi.socCenti = 5000u;
        st = evaluateFirmwareProtection(fi);
        assert(st.configured && st.held);
        assert(st.source == EldenFirmwareProtectionSource::LenovoManualInhibit);

        // Both Lenovo windows disabled (095100), standard BATTMGR 0x30 prop=24=1 (70/80) holds at 79% (even if prop=28=0)
        fi.lenovoEuRaw = 95100u;
        fi.hasBattCtrlEn = true; fi.battCtrlEn = 1u;
        fi.hasBattCtrlStart = true; fi.battCtrlStart = 70u;
        fi.hasBattCtrlEnd = true; fi.battCtrlEnd = 80u;
        fi.socCenti = 7900u;
        st = evaluateFirmwareProtection(fi);
        assert(st.configured && st.held);
        assert(st.source == EldenFirmwareProtectionSource::BattmgrChargeCtrl);
        assert(st.startPct == 70u && st.endPct == 80u);

        // Standalone manual inhibit (no window armed, battCtrlEn=0, prop=28=0, 60% not full) -> LenovoManualInhibit
        fi.battCtrlEn = 0u;
        fi.socCenti = 6000u;
        st = evaluateFirmwareProtection(fi);
        assert(st.configured && st.held && st.source == EldenFirmwareProtectionSource::LenovoManualInhibit);

        // Naturally full battery (BatteryStatus == 4 or socPct >= 100) with prop=28=0 must NOT be mislabeled as held/inhibit
        fi.batteryFull = true;
        st = evaluateFirmwareProtection(fi);
        assert(!st.configured && !st.held && st.source == EldenFirmwareProtectionSource::None);
        fi.batteryFull = false;
        fi.socCenti = 10000u;
        st = evaluateFirmwareProtection(fi);
        assert(!st.configured && !st.held && st.source == EldenFirmwareProtectionSource::None);

        // Full battery with a window still armed reports configured=true, held=false (UI still shows full)
        fi.lenovoNormalRaw = 176080u;
        fi.batteryFull = true;
        fi.socCenti = 9950u;
        st = evaluateFirmwareProtection(fi);
        assert(st.configured && !st.held && st.source == EldenFirmwareProtectionSource::LenovoNormalWindow);

        // Standard BATTMGR switch OFF + Lenovo OFF + prop=28=1 -> None
        fi.batteryFull = false;
        fi.lenovoNormalRaw = 95100u;
        fi.lenovoChgEn = 1u;
        fi.socCenti = 7900u;
        st = evaluateFirmwareProtection(fi);
        assert(!st.configured && !st.held && st.source == EldenFirmwareProtectionSource::None);

        // UBSan hygiene: int64_t netCurrentUA handles -INT32_MIN (+2147483648) cleanly
        fi.lenovoNormalRaw = 176080u;
        fi.netCurrentUA = -int64_t(INT32_MIN);
        st = evaluateFirmwareProtection(fi);
        assert(st.configured && !st.held);
    }

    // 13. Stage 2 Option 2A: explicit one-shot clear of latched 0x30/0x31 prop=24 (BATT_CHG_CTRL_EN = 0).
    {
        EldenChargeLimit ctrl;
        EldenChargeInput in;
        in.enabled = true;
        in.ready = true;
        in.telemetryValid = true;
        in.online = true;
        in.socCenti = 8000u;
        in.tempCentiC = 2810;
        in.mode = EldenChargeMode::Stock;
        in.hasBattCtrlEn = true;
        in.battCtrlEn = 1u;
        in.clearFwCtrlRequested = false;

        // 13a. Cold boot in Stock with prop=24=1 latched MUST emit ZERO automatic writes!
        auto w = ctrl.decide(in, 1000);
        assert(!w.valid);
        assert(ctrl.writesSent == 0 && ctrl.fwClearWritesSent == 0 && !ctrl.dirty);

        // 13b. Explicit user clear request emits ONLY {0x31, prop=24, val=0, tag=ELFW} without dirtying FCC!
        in.clearFwCtrlRequested = true;
        w = ctrl.decide(in, 2000);
        assert(w.valid);
        assert(w.opcode == PBM_OP_BATTERY_SET && w.property == PbmPropBattChgCtrlEn &&
               w.value == kEldenBattChgCtrlDisable && w.tag == kEldenFwCtrlClearWriteTag);
        assert(ctrl.fwClearWritesSent == 1 && ctrl.writesSent == 0);
        assert(!ctrl.dirty && !ctrl.needsRestore());
        ctrl.onAck(0, 2050);
        assert(ctrl.fwClearWritesOk == 1 && ctrl.fwClearWritesFailed == 0 && !ctrl.inFlight);

        // 13c. If prop=24 is already 0, explicit clear request emits ZERO writes!
        in.battCtrlEn = 0u;
        in.clearFwCtrlRequested = true;
        w = ctrl.decide(in, 3000);
        assert(!w.valid && ctrl.fwClearWritesSent == 1);

        // 13d. Dirty FCC=0 (from Limit80) returning to Stock with prop=24=1 latched:
        //      MUST restore FCC=13 A FIRST, then emit prop=24=0 on the following cycle!
        in.battCtrlEn = 1u;
        in.mode = EldenChargeMode::Limit80;
        in.clearFwCtrlRequested = false;
        w = ctrl.decide(in, 4000);
        assertWireSafe(w);
        assert(w.property == PbmPropChargeControlLimit && w.value == kEldenFccHoldUA);
        ctrl.onAck(0, 4050);
        assert(ctrl.dirty && ctrl.isHeld());

        in.mode = EldenChargeMode::Stock;
        in.clearFwCtrlRequested = true;
        w = ctrl.decide(in, 5000);
        assertWireSafe(w);
        assert(w.property == PbmPropChargeControlLimit && w.value == kEldenFccStockUA);
        ctrl.onAck(0, 5050);
        assert(!ctrl.dirty && !ctrl.isHeld());

        w = ctrl.decide(in, 5100);
        assert(w.valid && w.opcode == PBM_OP_BATTERY_SET &&
               w.property == PbmPropBattChgCtrlEn && w.value == 0u);
        ctrl.onAck(0, 5150);
        assert(ctrl.fwClearWritesSent == 2 && ctrl.fwClearWritesOk == 2);

        // 13e. Thermal hold (>= 45 C) or stopping MUST block prop=24=0!
        in.tempCentiC = 4550;
        in.clearFwCtrlRequested = true;
        w = ctrl.decide(in, 6000);
        assertWireSafe(w);
        assert(w.property == PbmPropChargeControlLimit && w.value == kEldenFccHoldUA);
        ctrl.onAck(0, 6050);

        in.stopping = true;
        w = ctrl.decide(in, 6500);
        assertWireSafe(w);
        assert(w.property == PbmPropChargeControlLimit && w.value == kEldenFccStockUA);
        ctrl.onAck(0, 6550);
        // Still stopping with dirty==false: must NOT emit prop=24=0 during shutdown
        w = ctrl.decide(in, 6600);
        assert(!w.valid && ctrl.fwClearWritesSent == 2);
        in.stopping = false;
        in.tempCentiC = 2800;

        // 13f. Transport reset during in-flight prop=24 clear does NOT arm FCC restore (dirty stays false)
        w = ctrl.decide(in, 7000);
        assert(w.valid && w.property == PbmPropBattChgCtrlEn && w.value == 0u);
        ctrl.onTransportReset(true);
        assert(!ctrl.inFlight && !ctrl.dirty && !ctrl.needsRestore());

        // 13g. Send/ACK failure tracks fwClearWritesFailed cleanly without dirtying FCC
        w = ctrl.decide(in, 8000);
        assert(w.valid && w.property == PbmPropBattChgCtrlEn);
        ctrl.onAck(-60, 8100);
        assert(ctrl.fwClearWritesFailed == 1 && ctrl.fwClearLastResult == -60 && !ctrl.dirty);

        // 13h. judgeEldenControls validation for elden-clear-fw-charge-ctrl
        EldenChargeControlRequest req;
        req.hasClearFwCtrl = true; req.clearFwCtrlNumber = true; req.clearFwCtrlValue = 1u;
        assert(judgeEldenControls(req, true, true) == EldenControlAnswer::Apply);
        assert(judgeEldenControls(req, true, false) == EldenControlAnswer::NotPrivileged);
        assert(judgeEldenControls(req, false, true) == EldenControlAnswer::Unsupported);
        req.clearFwCtrlValue = 0u;
        assert(judgeEldenControls(req, true, true) == EldenControlAnswer::BadArgument);
        req.clearFwCtrlValue = 2u;
        assert(judgeEldenControls(req, true, true) == EldenControlAnswer::BadArgument);
        req.clearFwCtrlNumber = false; req.clearFwCtrlValue = 1u;
        assert(judgeEldenControls(req, true, true) == EldenControlAnswer::BadArgument);
    }

    printf("PASS: all 13 EldenChargeLimit host unit test suites passed!\n");
    return 0;
}
