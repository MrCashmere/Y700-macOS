// SPDX-License-Identifier: BSD-2-Clause-Patent
static void hotplug() {
    Replay x;
    assert(x.send(0,true));
    x.data[PbmUsbOnline]=0;
    x.data[PbmWlsOnline]=1;
    x.refresh();
    assert(!x.b.queued && !x.c.requested && !x.c.model.fwClearWritesSent);

    Replay y;
    assert(y.send(0,true)); y.refresh(); y.write(24,0);
    y.data[PbmChgCtrlEn]=0;
    y.data[PbmUsbOnline]=0;
    y.refresh();
    assert(!y.c.verified && !y.c.verifying);

    Replay heat;
    heat.data[PbmTemperature]=4600;
    heat.refresh(); heat.write(10,0); heat.refresh();
    heat.data[PbmTemperature]=4300;
    for (int n=0; n<8; ++n) {
        heat.data[PbmUsbOnline]=0;
        heat.refresh(); heat.write(10,kEldenFccStockUA); heat.refresh();
        heat.data[PbmUsbOnline]=1;
        heat.refresh();
        assert(heat.b.queued && heat.c.model.thermalHeld);
        heat.write(10,0); heat.refresh();
    }
    heat.data[PbmTemperature]=4200;
    heat.refresh(); heat.write(10,kEldenFccStockUA); heat.refresh();
    assert(!heat.c.model.needsRestore());

    Replay band;
    assert(band.send(3));
    band.data[PbmTemperature]=4600;
    band.refresh(); band.write(10,0); band.refresh();
    band.data[PbmCapacity]=5500;
    band.data[PbmTemperature]=4300;
    band.data[PbmUsbOnline]=0;
    band.refresh(); band.write(10,kEldenFccStockUA); band.refresh();
    band.data[PbmWlsOnline]=1;
    band.refresh(); band.write(10,0); band.refresh();
    assert(band.c.observedHold && band.c.model.thermalHeld && band.c.model.modeHeld);
    band.data[PbmTemperature]=4200;
    band.refresh();
    assert(!band.b.queued && !band.c.model.thermalHeld && band.c.model.modeHeld);
    band.data[PbmCapacity]=4000;
    band.refresh(); band.write(10,kEldenFccStockUA); band.refresh();
    assert(!band.c.model.needsRestore());

    // Do not authorize the first batch with the new cable and the old SOC.
    Replay mixed;
    assert(mixed.send(2));
    mixed.data[PbmUsbOnline]=0;
    mixed.data[PbmWlsOnline]=1;
    mixed.refresh(-1,false,true,false);
    assert(!mixed.c.valid && !mixed.b.queued && mixed.b.cursor<PbmFields);
    mixed.data[PbmCapacity]=800;
    mixed.refresh();
    assert(!mixed.b.queued && mixed.c.valid && mixed.c.inputPort==2);

    // If current readings pick alternating routes, one extra scan is enough.
    Replay jitter;
    jitter.data[PbmWlsOnline]=1;
    for (int i=0;i<16;i++) {
        jitter.data[PbmWlsCurrent]=(i%2) ? 0 : 1400000;
        jitter.data[PbmUsbCurrent]=(i%2) ? 1400000 : 0;
        jitter.refresh(-1,false,true,false);
        assert(!jitter.c.controlReady(jitter.now) && !jitter.c.canRequest(jitter.now) && !jitter.b.queued);
        assert((jitter.b.cursor<PbmFields)==(i==0));
    }
    jitter.refresh();
    assert(jitter.c.valid);

    using namespace chargeworker;
    Replay command;
    assert(command.send(0,true)); command.refresh();
    load(command);
    assert(pagani_bm_next(&session.battery,command.tx)==24 && currentChargeWrite(session));
    session.contract.linked=session.contract.status_valid=session.contract.connected=1;
    session.contract.connector=1;
    session.contract.updated_ms=clockMs;
    assert(!currentChargeWrite(session)); // OTG role took the charging port
    command.prepareReply();
    assert(erhai_battery_receive(&session.battery,command.rx,24)==PbmSetDone);
    chargeStep(++clockMs,false,false);
    assert(!y700charge.verifying && !y700charge.model.fwClearWritesOk);
    load(command);
    assert(pagani_bm_next(&session.battery,command.tx)==24);
    chargeInputEvent();
    assert(!currentChargeWrite(session) && !y700charge.valid && refreshNow);
    assert(erhai_battery_receive(&session.battery,command.rx,24)==PbmSetDone);
    chargeStep(++clockMs,false,true);
    assert(!y700charge.verifying && !y700charge.model.fwClearWritesOk);

    Replay same;
    load(same);
    const auto old=ints["EldenChargeInputGeneration"];
    assert(ints["EldenChargeInputPort"]==1);
    chargeInputEvent();
    chargeInputEvent();  // unplug then attach to the same socket before the next pump
    for (auto &t:session.readAt) t=++clockMs;
    chargeStep(++clockMs,true,true);
    assert(ints["EldenChargeInputGeneration"]>old && ints["EldenChargeInputPort"]==1);
    assert(y700charge.canRequest(clockMs));
    who=CallerPrivilege::Console;
    OSNumber yes,version;
    yes.value=1;
    version.value=old;
    OSDictionary d;
    d.fields["elden-clear-fw-charge-ctrl"]=&yes;
    d.fields["elden-clear-input-generation"]=&version;
    assert(chargeRequest(&d)==kIOReturnNotReady && !y700charge.requested);
    version.value=ints["EldenChargeInputGeneration"];
    assert(chargeRequest(&d)==kIOReturnSuccess);
    pagani_bm_refresh(&session.battery,1);
    chargeInputEvent();
    assert(!y700charge.requested && y700charge.discardBatch);
    chargeStep(++clockMs,true,true);
    assert(!y700charge.valid && !session.battery.queued);
    puts("PASS repeated charger attach, thermal guard, input swap, OTG role and superseded clear");
}
