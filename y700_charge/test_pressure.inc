// SPDX-License-Identifier: BSD-2-Clause-Patent
// Alternate the measured leader without disconnecting either physical supply.
static void choosePort(Replay &r, unsigned port) {
    r.data[PbmUsbOnline]=r.data[PbmWlsOnline]=1;
    r.data[PbmUsbCurrent]=port == 1 ? 1500000 : 0;
    r.data[PbmWlsCurrent]=port == 2 ? 1500000 : 0;
    r.now+=5000;
    r.refresh(-1,false,true,false);
}
static void pressure() {
    Replay lower;
    assert(lower.send(2));
    lower.data[PbmChargeLimitMax]=7500000;
    choosePort(lower,2);
    lower.refresh(PbmChargeLimitMax,true,true,false);
    assert(!lower.b.queued && lower.c.limitConflict && !lower.c.controlReady(lower.now));

    // Corrupt one field at a time in a hot, dual-input replay. Neither
    // optional firmware permission nor ordinary mode writes may leak through.
    unsigned faults=0;
    for (int second : {1,2}) for (bool timeout : {true,false})
    for (int field : {PbmStatus,PbmPresent,PbmCapacity,PbmVoltage,PbmCurrent,
                      PbmTemperature,PbmChargeLimit,PbmUsbVoltage,PbmWlsVoltage}) {
        Replay bad;
        assert(bad.send(0,true));
        choosePort(bad,3-second);
        bad.data[PbmTemperature]=4600;
        bad.data[PbmUsbCurrent]=second==1?1500000:0;
        bad.data[PbmWlsCurrent]=second==2?1500000:0;
        bad.now+=5000;
        bad.refresh(field,timeout,true,false);
        assert(!bad.c.requested && !bad.c.canRequest(bad.now));
        if (field == (second == 1 ? PbmUsbVoltage : PbmWlsVoltage)) {
            // The second supply cannot qualify. The original port and
            // battery are still valid and must retain the thermal guard.
            assert(bad.c.inputPort==unsigned(3-second) && bad.c.model.thermalHeld);
            bad.write(10,0);
        } else assert(!bad.b.queued);
        ++faults;
    }
    assert(faults==36);

    Replay dual;
    dual.data[PbmTemperature]=4600;
    choosePort(dual,2); // First transition may mix old and new power samples.
    assert(!dual.b.queued);
    choosePort(dual,1);
    assert(dual.b.queued && dual.c.model.thermalHeld);
    dual.write(10,0);
    choosePort(dual,2);
    assert(!dual.b.queued && dual.c.observedHold && !dual.c.canRequest(dual.now));
    assert(!strcmp(dual.c.status(dual.now),"switching-input"));
    dual.data[PbmTemperature]=4300;
    dual.data[PbmCapacity]=900;
    choosePort(dual,1);
    assert(dual.b.queued && dual.c.original==kEldenFccStockUA);
    dual.write(10,kEldenFccStockUA);
    choosePort(dual,2);
    assert(!dual.c.model.needsRestore() && !dual.b.queued);
    dual.data[PbmCapacity]=1100;
    choosePort(dual,1);
    assert(dual.b.queued && dual.c.model.thermalHeld);
    dual.write(10,0);
    choosePort(dual,2);
    assert(dual.c.observedHold);

    Replay low;
    low.data[PbmTemperature]=4600;
    low.refresh(); low.write(10,0); low.refresh();
    low.data[PbmCapacity]=900;
    low.data[PbmTemperature]=4300;
    low.refresh(); low.write(10,kEldenFccStockUA); low.refresh();
    for(int n=0;n<10;n++) {
        low.c.wake();
        memset(low.times,0,sizeof low.times);
        low.reset(false); low.reset(true);
        low.refresh(); low.refresh(PbmChargeLimit,true);
        assert(!low.b.queued && !low.c.controlReady(low.now) && !low.c.observedHold);
    }
    low.c.wake(); memset(low.times,0,sizeof low.times);
    low.now+=30000;
    low.data[PbmCapacity]=1100;
    low.refresh();
    assert(low.b.queued && low.c.model.thermalHeld);
    low.write(10,0); low.refresh();
    low.data[PbmTemperature]=4200;
    low.refresh(); low.write(10,kEldenFccStockUA); low.refresh();

    // A reset in the middle of a hold must not defeat the retry timer.
    Replay restart;
    assert(restart.send(2)); restart.refresh();
    assert(pagani_bm_next(&restart.b,restart.tx)==24);
    for (int n=0;n<12;n++) {
        restart.reset(false); restart.reset(true);
        restart.refresh(); restart.refresh();
        assert(!restart.b.queued && restart.c.model.writesSent==1);
    }
    restart.now+=10001;
    restart.refresh(); restart.write(10,0); restart.refresh();
    assert(restart.c.observedHold);

    // The transport may finish at the deadline. Only a live request can
    // enter readback and no transport answer alone confirms the new value.
    for (bool clear : {false,true}) for (int delay : {-1,2499,2500,2501}) {
        Replay tx;
        assert(tx.send(clear?0:1,clear)); tx.refresh();
        assert(pagani_bm_next(&tx.b,tx.tx)==24);
        tx.prepareReply();
        const auto at=tx.c.issuedAt;
        assert(at>0 && erhai_battery_receive(&tx.b,tx.rx,24)==PbmSetDone);
        tx.c.ack(tx.b,delay<0 ? at-1 : at+unsigned(delay));
        const bool timely=delay>=0 && delay<=2500;
        assert(tx.c.verifying==(clear && timely));
        assert(tx.c.fccReadback==(!clear && timely));
        assert(!tx.c.verified && !tx.c.observedHold && !tx.b.queued);
        assert(erhai_battery_receive(&tx.b,tx.rx,24)==PbmIgnored);
    }
    // PBM replies are drained before the pump's timeout handler. An old
    // success response must be rejected even when it wins that race.
    for (bool clear : {false,true}) for (bool woke : {false,true}) {
        Replay late;
        assert(late.send(clear?0:1,clear)); late.refresh();
        assert(pagani_bm_next(&late.b,late.tx)==24);
        late.prepareReply();
        if (woke) {
            late.c.wake();
            memset(late.times,0,sizeof late.times);
        } else late.now+=2501;
        assert(erhai_battery_receive(&late.b,late.rx,24)==PbmSetDone);
        late.c.ack(late.b,++late.now);
        assert(!late.c.verifying && !late.c.fccReadback && !late.c.model.inFlight);
        assert(!late.c.model.writesOk && !late.c.model.fwClearWritesOk);
        late.data[clear?PbmChgCtrlEn:PbmChargeLimit]=0;
        late.refresh();
        assert(!late.c.verified && !late.c.observedHold && !late.b.queued);
        if(!clear) assert(late.c.model.needsRestore());
    }
    puts("PASS alternating dual input safety, 36 probe faults, low battery rearm, interrupted hold cooldown and expired SET replies");
}

static void probes() {
    using namespace chargeworker;
    Replay r;
    assert(r.c.probeComplete);
    load(r);
    assert(ints["EldenFirmwareProbeComplete"]);
    r.now+=71000;
    r.refresh(-1,false,false);
    load(r);
    assert(r.c.valid && !r.c.probeComplete && !ints["EldenFirmwareProbeComplete"]);
    r.refresh();
    assert(r.c.probeComplete);
    r.refresh(PbmTemperature);
    assert(!r.c.valid && r.c.probeComplete);
    for (int id=PbmChgCtrlEn;id<=PbmLenovoBpEu;++id) {
        r.refresh(id,true);
        assert(r.c.valid && !r.c.probeComplete && !r.c.canRequest(r.now));
        const auto saved = r.data[id];
        r.data[id]=INT32_MAX;
        r.refresh();
        assert(!r.c.probeComplete);
        r.data[id]=saved;
        r.refresh();
        assert(r.c.probeComplete);
    }
    r.data[PbmChgCtrlEn]=0;
    r.data[PbmChgCtrlStart]=r.data[PbmChgCtrlEnd]=0;
    r.data[PbmLenovoChgEn]=1;
    r.data[PbmLenovoBpNormal]=r.data[PbmLenovoBpEu]=0;
    r.refresh();
    assert(r.c.probeComplete && !r.c.firmware.configured);
    r.data[PbmChgCtrlStart]=95; r.data[PbmChgCtrlEnd]=100;
    r.refresh();
    assert(r.c.probeComplete && !r.c.firmware.configured);
    r.c.wake(); assert(!r.c.probeComplete);
    r.refresh(); assert(r.c.probeComplete);
    r.reset(false); assert(!r.c.probeComplete);

    Replay cleared;
    assert(cleared.send(0,true)); cleared.refresh(); cleared.write(24,0);
    assert(!cleared.c.probeComplete && !cleared.c.verified);
    cleared.data[PbmChgCtrlEn]=0;
    cleared.refresh(PbmLenovoBpEu);
    assert(!cleared.c.probeComplete && cleared.c.verified && cleared.c.valid);
    puts("PASS six independent optional probes, disabled windows, freshness and clear verification");
}
