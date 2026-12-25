// SPDX-License-Identifier: BSD-2-Clause-Patent
// Adapted from chenyuhao0628/legion-y700-gen4-macos@63bb0b66, patch 05,
// ErhaiPower.cpp. See ../LICENSES/legion-y700-gen4-macos.txt.
// Included inside the owning erhaipower namespace after reset(), before sample().
static void publishCharge(uint64_t now) {
    IOLockLock(runtime.lock);
    const auto snapshot = y700charge;
    IOLockUnlock(runtime.lock);
    const auto &ec = snapshot.model;
    const auto &fw = snapshot.firmware;
    flag("EldenChargeCtrlEnabled", snapshot.enabled && !snapshot.stopping);
    flag("EldenChargeTelemetryValid", snapshot.valid);
    number("EldenChargeInputPort", snapshot.valid ? snapshot.inputPort : 0);
    number("EldenChargeInputGeneration",snapshot.inputGeneration,64);
    flag("EldenChargeControlReady", snapshot.controlReady(now));
    runtime.service->setProperty("EldenChargeControlStatus", snapshot.status(now));
    number("EldenOriginalFccUA", snapshot.original);
    runtime.service->setProperty("EldenChargeMode", eldenChargeModeName(snapshot.mode));
    number("EldenChargeModeCode", uint32_t(snapshot.mode));
    number("EldenChargeLimitPercent", ec.effectiveLimitPct);
    flag("EldenChargeHeld", snapshot.observedHold);
    flag("EldenChargeThermalHeld", ec.thermalHeld && snapshot.observedHold);
    flag("EldenChargeDirty", ec.dirty);
    flag("EldenChargeWritePending", snapshot.pending());
    flag("EldenChargeReadbackMismatch", snapshot.mismatch);
    if (snapshot.original) {
        number("EldenChargeTargetFccUA", ec.targetFccUA);
        number("EldenChargeAppliedFccUA", ec.appliedFccUA);
    } else {
        runtime.service->removeProperty("EldenChargeTargetFccUA");
        runtime.service->removeProperty("EldenChargeAppliedFccUA");
    }
    number("EldenChargeWritesSent", ec.writesSent);
    number("EldenChargeWritesOk", ec.writesOk);
    number("EldenChargeWritesFailed", ec.writesFailed);
    number("EldenChargeLastResult", uint64_t(int64_t(ec.lastResult)), 64);
    number("FirmwareProtectionProbeErrors", session.battery.optional_errors);
    flag("EldenFirmwareProbeComplete", snapshot.probeComplete &&
         BoardCharge::recent(now,snapshot.firmwareAt,70000));
    flag("EldenFirmwareProtectionActive", fw.configured);
    flag("EldenFirmwareProtectionHeld", fw.held);
    number("EldenFirmwareProtectionStartPct", fw.startPct);
    number("EldenFirmwareProtectionEndPct", fw.endPct);
    runtime.service->setProperty("EldenFirmwareProtectionSource", eldenFirmwareProtectionSourceName(fw.source));
    flag("EldenFwCtrlClearAllowed", snapshot.canRequest(now));
    flag("EldenFwCtrlClearPending", snapshot.requested || snapshot.clearing() || snapshot.verifying);
    flag("EldenFwCtrlClearVerified", snapshot.verified);
    number("EldenFwCtrlClearWritesSent", ec.fwClearWritesSent);
    number("EldenFwCtrlClearWritesOk", ec.fwClearWritesOk);
    number("EldenFwCtrlClearWritesFailed", ec.fwClearWritesFailed);
    number("EldenFwCtrlClearLastResult", uint64_t(int64_t(ec.fwClearLastResult)), 64);
}

// Called by the sole inbox consumer. Even if the selected port number
// returns to the original one in this batch, revoke the old confirmation.
static void chargeInputEvent() {
    IOLockLock(runtime.lock);
    y700charge.wake();
    y700charge.discardBatch = session.battery.cursor < PbmFields;
    bzero(session.readAt, sizeof(session.readAt));
    refreshNow = true;
    IOLockUnlock(runtime.lock);
}

static unsigned chargePort(const Session &s, uint64_t now) {
    const auto &c = s.contract;
    const auto input = y700Input(s.battery,c,now);
    if (!input.online || (c.linked && c.status_valid && c.connected &&
        c.connector == input.port && !c.sink)) return 0;
    if (!BoardCharge::recent(now,s.readAt[input.port == 1 ? PbmUsbOnline : PbmWlsOnline],10000) ||
        !BoardCharge::recent(now,s.readAt[input.port == 1 ? PbmUsbVoltage : PbmWlsVoltage],10000))
        return 0;
    return input.port;
}

// Check again immediately before transmit. Neither a port event nor a queue
// slot is authority to send a SET on a new PMIC service generation.
static bool currentChargeWrite(const Session &s) {
    uint32_t generation;
    if (sm8750_qrtr_charger_pd(&generation) != pdUp || generation != s.pd) return false;
    const auto &sent = s.battery.flight;
    const auto now = uptimeMs();
    const auto port = chargePort(s,now);
    IOLockLock(runtime.lock);
    const bool current = runtime.up && runtime.epoch == s.epoch && s.ready &&
        y700charge.sameInput(s.battery,port) && y700charge.canSend(sent,now) &&
        (!pdStop || (sent.property == PbmPropChargeControlLimit && sent.value == y700charge.original));
    IOLockUnlock(runtime.lock);
    return current;
}

static void chargeStep(uint64_t now, bool completed, bool recheck) {
    PbmState &b = session.battery;
    const bool done = session.setDone != b.last_set_done;
    const auto port = chargePort(session,now);
    uint32_t generation;
    const bool livePD = (!done && !completed) ||
        (sm8750_qrtr_charger_pd(&generation) == pdUp && generation == session.pd);
    IOLockLock(runtime.lock);
    const bool live = livePD && runtime.up && runtime.epoch == session.epoch && session.ready;
    if (done) {
        session.setDone = b.last_set_done;
        if (live) {
            if (y700charge.clearing() && y700charge.inputKnown &&
                !y700charge.sameInput(b,port)) y700charge.wake();
            y700charge.ack(b, now);
        }
        IOLockWakeup(runtime.lock, &pdStop, false);
    }
    const bool expired = y700charge.expire(now);
    if (live) {
        y700charge.step(b, session.readAt, port, now, completed);
    }
    const bool changed = completed || done || recheck || pdStop || expired;
    if (completed || expired)
        IOLockWakeup(runtime.lock, &pdStop, false);
    IOLockUnlock(runtime.lock);
    if (changed) publishCharge(now);
}

// Notify the worker, never race it by sending the restore from a PM callback.
// GLINK may already be down. A timeout is reported, never counted as an ACK.
static void chargeStop() {
    IOLockLock(runtime.lock);
    if (!pdStop) {
        pdStop = true;
        y700charge.stop();
        refreshNow = true;
        signal();
    }
    const uint64_t end = uptimeMs() + 4000;
    while (y700charge.ready && y700charge.model.needsRestore() && uptimeMs() < end) {
        uint64_t deadline;
        clock_interval_to_deadline(100, kMillisecondScale, &deadline);
        IOLockSleepDeadline(runtime.lock, &pdStop, deadline, THREAD_UNINT);
    }
    const bool unconfirmed = y700charge.model.needsRestore();
    IOLockUnlock(runtime.lock);
    if (unconfirmed) IOLog("Y700Charge: unresolved host hold at shutdown\n");
}

static IOReturn chargeNotice(void *, void *, UInt32 what, IOService *, void *, vm_size_t) {
    if (what == kIOMessageSystemWillPowerOff || what == kIOMessageSystemWillRestart)
        chargeStop();
    return kIOReturnSuccess;
}

static IOReturn chargeRequest(OSObject *properties) {
    auto *d = OSDynamicCast(OSDictionary, properties);
    if (!d) return kIOReturnBadArgument;
    auto *mode = d->getObject("elden-charge-mode");
    auto *clear = d->getObject("elden-clear-fw-charge-ctrl");
    auto *generation = OSDynamicCast(OSNumber,d->getObject("elden-clear-input-generation"));
    if (clear ? (mode || !generation || d->getCount() != 2) :
                (!mode || d->getCount() != 1)) return kIOReturnBadArgument;
    const auto expected = generation ? generation->unsigned64BitValue() : 0;
    auto *n = OSDynamicCast(OSNumber, mode ? mode : clear);
    EldenChargeControlRequest r{};
    r.hasMode = mode != nullptr;
    r.hasClearFwCtrl = clear != nullptr;
    r.modeNumber = r.clearFwCtrlNumber = n != nullptr;
    r.modeValue = r.clearFwCtrlValue = n ? n->unsigned64BitValue() : 0;
    const bool privileged = callerPrivilege(current_task()) != CallerPrivilege::None;
    switch (judgeEldenControls(r, y700charge.enabled, privileged)) {
        case EldenControlAnswer::Unsupported: return kIOReturnUnsupported;
        case EldenControlAnswer::NotPrivileged: return kIOReturnNotPrivileged;
        case EldenControlAnswer::BadArgument: return kIOReturnBadArgument;
        case EldenControlAnswer::Apply: break;
    }
    IOLockLock(runtime.lock);
    const bool accepted = runtime.up &&
        (!clear || (expected && expected == y700charge.inputGeneration && y700charge.inputPort)) &&
        y700charge.request(r, uptimeMs());
    if (accepted) {
        refreshNow = true;
        signal();
    }
    IOLockUnlock(runtime.lock);
    return accepted ? kIOReturnSuccess : kIOReturnNotReady;
}
