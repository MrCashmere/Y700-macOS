// SPDX-License-Identifier: BSD-2-Clause-Patent
// Exercise faults with a real PBM request outstanding and the same 10 / 5 s clocks.
static void incidents() {
    // Two equally valid BATTMGR windows still require separate confirmation.
    for (auto field : {PbmChgCtrlStart, PbmChgCtrlEnd}) {
        Replay changed;
        assert(changed.send(0,true));
        changed.data[field]--;
        changed.refresh();
        assert(!changed.b.queued && !changed.c.requested && !changed.c.clearing());
        changed.refresh();
        assert(!changed.b.queued && changed.c.model.fwClearWritesSent==0 && changed.c.canRequest(changed.now));
        assert(changed.send(0,true));
        changed.refresh(); changed.write(24,0);
    }
    // A PMIC restart while hot cannot be permission to raise FCC.
    Replay hot;
    hot.data[PbmTemperature]=4600;
    hot.refresh(); hot.write(10,0); hot.refresh();
    assert(hot.c.observedHold && hot.c.model.thermalHeld);
    for (int t : {4600,4300}) {
        hot.reset(false); hot.reset(true); hot.refresh();
        hot.data[PbmTemperature]=t;
        hot.refresh();
        assert(!hot.b.queued && hot.c.observedHold && hot.c.model.thermalHeld);
    }
    hot.refresh(PbmTemperature);
    assert(!hot.b.queued);
    hot.data[PbmTemperature]=4200;
    hot.refresh(); hot.write(10,kEldenFccStockUA); hot.refresh();
    assert(!hot.c.model.needsRestore());
    Replay unknown;
    unknown.data[PbmTemperature]=4600;
    unknown.refresh();
    assert(pagani_bm_next(&unknown.b,unknown.tx)==24);
    unknown.prepareReply();
    unknown.reset(false); unknown.reset(true);
    unknown.data[PbmChargeLimit]=0;
    unknown.refresh();
    assert(erhai_battery_receive(&unknown.b,unknown.rx,24)==PbmIgnored);
    unknown.data[PbmTemperature]=4300;
    unknown.refresh();
    assert(!unknown.c.observedHold && !unknown.b.queued && unknown.c.model.needsRestore());
    unknown.data[PbmTemperature]=4200;
    unknown.refresh(); unknown.write(10,kEldenFccStockUA); unknown.refresh();
    assert(!unknown.c.model.needsRestore());

    // At 55% the 40-60 mode still owes a pause if we arrived from 60%.
    Replay window;
    assert(window.send(3)); window.refresh(); window.write(10,0); window.refresh();
    window.data[PbmCapacity]=5500;
    window.reset(false); window.reset(true); window.refresh(); window.refresh();
    assert(!window.b.queued && window.c.observedHold);
    window.data[PbmCapacity]=4000;
    window.refresh(); window.write(10,kEldenFccStockUA); window.refresh();
    assert(!window.c.model.needsRestore());

    // An invalid reading is not a request to undo an existing mode hold.
    Replay gap;
    assert(gap.send(2)); gap.refresh(); gap.write(10,0); gap.refresh();
    gap.refresh(PbmTemperature,true);
    assert(!gap.b.queued && !gap.c.valid && !gap.c.controlReady(gap.now));
    gap.refresh(PbmUsbOnline,true);
    assert(!gap.b.queued);
    gap.data[PbmCapacity]=950;
    gap.data[PbmUsbOnline]=0;
    gap.refresh();
    gap.write(10,kEldenFccStockUA);
    gap.refresh();
    assert(!gap.c.model.needsRestore() && !gap.b.queued);

    // The controller can apply a release without delivering its ACK.
    Replay lost;
    assert(lost.send(1)); lost.refresh(); lost.write(10,0); lost.refresh();
    assert(lost.send(0)); lost.refresh();
    assert(pagani_bm_next(&lost.b,lost.tx)==24);
    lost.prepareReply();
    lost.reset(false); lost.reset(true);
    assert(erhai_battery_receive(&lost.b,lost.rx,24)==PbmIgnored);
    lost.data[PbmChargeLimit]=kEldenFccStockUA;
    lost.refresh(); lost.refresh();
    assert(!lost.b.queued && !lost.c.model.needsRestore() && lost.c.model.writesOk==1);

    // Repeated link changes do not waive the retry delay after a failed release.
    Replay fail;
    assert(fail.send(1)); fail.refresh(); fail.write(10,0); fail.refresh();
    assert(fail.send(0)); fail.refresh(); fail.write(10,kEldenFccStockUA,-60);
    for (int i=0;i<4;i++) {
        fail.reset(false); fail.reset(true);
        fail.refresh(); fail.refresh();
        assert(!fail.b.queued && fail.c.model.needsRestore());
    }
    fail.now+=10000; fail.refresh(); fail.write(10,kEldenFccStockUA); fail.refresh();
    assert(!fail.c.model.needsRestore());

    // An automatic transition from Bypass to Stock must keep this timer too.
    Replay unplug;
    assert(unplug.send(1)); unplug.refresh(); unplug.write(10,0); unplug.refresh();
    unplug.data[PbmUsbOnline]=0;
    unplug.refresh(); unplug.write(10,kEldenFccStockUA,-60);
    unplug.reset(false); unplug.reset(true); unplug.refresh(); unplug.refresh();
    assert(!unplug.b.queued && unplug.c.model.needsRestore());

    // Invalidate an already prepared one-shot firmware SET before sleeping.
    using namespace chargeworker;
    Replay command;
    assert(command.send(0,true)); command.refresh();
    load(command);
    assert(pagani_bm_next(&session.battery,command.tx)==24 && currentChargeWrite(session));
    y700charge.wake();
    assert(!currentChargeWrite(session));
    load(command);
    assert(pagani_bm_next(&session.battery,command.tx)==24);
    clockMs+=13000;
    assert(!currentChargeWrite(session));
    load(command);
    assert(pagani_bm_next(&session.battery,command.tx)==24);
    command.prepareReply();
    assert(erhai_battery_receive(&session.battery,command.rx,24)==PbmSetDone);
    ++runtime.epoch;
    chargeStep(++clockMs,false,false);
    assert(!y700charge.verifying && !y700charge.model.fwClearWritesOk);
    load(command);
    assert(pagani_bm_next(&session.battery,command.tx)==24);
    assert(erhai_battery_receive(&session.battery,command.rx,24)==PbmSetDone);
    ++generation;
    chargeStep(++clockMs,false,false);
    assert(!y700charge.verifying && !y700charge.model.fwClearWritesOk);
    --generation;
    puts("PASS thermal and SOC reconnect, missing temperature and input, low unplug, ACK loss, retry timer, changed firmware thresholds and stale commands");
}
