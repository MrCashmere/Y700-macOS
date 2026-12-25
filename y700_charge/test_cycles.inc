// SPDX-License-Identifier: BSD-2-Clause-Patent
// Time progresses at the worker's 5 s / 60 s rates instead of one slow scan per decision.
static void cadence() {
    Replay a;
    assert(a.send(1));
    a.refresh();
    a.write(10,0);
    a.refresh(-1,false,false);
    assert(a.c.observedHold && a.send(0));
    a.refresh();
    a.write(10,kEldenFccStockUA);
    // Successful wire reply, but the next two scans still report paused.
    a.data[PbmChargeLimit]=0;
    a.refresh(-1,false,false);
    assert(a.c.original==kEldenFccStockUA && a.c.model.needsRestore());
    assert(!a.b.queued);
    a.now+=5000;
    a.refresh(-1,false,false);
    assert(!a.b.queued);
    a.now+=5000;
    a.refresh(-1,false,false);
    a.write(10,kEldenFccStockUA);
    a.refresh(-1,false,false);
    assert(a.c.controlReady(a.now) && !a.c.model.needsRestore());

    Replay b;
    assert(b.send(2));
    b.refresh();
    b.write(10,0);
    b.data[PbmChargeLimit]=kEldenFccStockUA;
    b.refresh(-1,false,false);
    assert(!b.c.observedHold && !b.b.queued);
    b.now+=10000;
    b.refresh(-1,false,false);
    b.write(10,0);
    b.refresh(-1,false,false);
    assert(b.c.observedHold);

    Replay s;
    const auto oldest=s.times[PbmStatus];
    assert(!s.c.controlReady(oldest+10001));
    for(int i=0;i<11;i++) {
        s.now+=5000;
        s.refresh(-1,false,false);
        assert(s.c.canRequest(s.now));
    }
    s.now+=5000;
    s.refresh();
    assert(s.c.canRequest(s.now));
    // A slower maximum below our factory target must not become permission
    // to write merely because a later probe failed or dropped out.
    s.data[PbmChargeLimitMax]=8000000;
    s.refresh();
    assert(!s.send(1));
    s.refresh(PbmChargeLimitMax);
    assert(!s.send(1));
    s.now+=71000;
    s.refresh(-1,false,false);
    assert(!s.send(1));

    Replay wake;
    assert(wake.send(1));
    wake.refresh();
    wake.write(10,0);
    wake.refresh(-1,false,false);
    assert(wake.c.observedHold);
    wake.c.wake();
    memset(wake.times,0,sizeof(wake.times));
    wake.now+=60000;
    // A cycle straddling sleep delivered only the FCC and USB replies.
    wake.times[PbmChargeLimit]=wake.now;
    wake.c.step(wake.b,wake.times,true,wake.now,true);
    assert(!wake.b.queued && !wake.c.valid && !wake.c.observedHold);
    wake.refresh();
    assert(wake.c.observedHold && !wake.b.queued);
    wake.reset(false); wake.reset(true);
    wake.refresh();
    assert(!wake.b.queued); // first cycle identifies the layout only
    wake.refresh(PbmChargeLimit);
    assert(!wake.b.queued && !wake.c.controlReady(wake.now));
    wake.refresh();
    wake.write(10,kEldenFccStockUA);
    assert(wake.c.pending() && !wake.send(1));
    wake.now+=13000;
    wake.refresh(PbmChargeLimit);
    assert(!wake.c.pending() && wake.c.mismatch && wake.c.model.needsRestore() && !wake.b.queued);

    // Shutdown must still process the readback after its one allowed restore attempt.
    Replay stop;
    assert(stop.send(1)); stop.refresh(); stop.write(10,0); stop.refresh();
    stop.c.stop();
    stop.c.step(stop.b,stop.times,true,++stop.now,false);
    stop.write(10,kEldenFccStockUA);
    stop.refresh();
    assert(!stop.c.pending() && !stop.c.model.needsRestore() && !stop.b.queued);

    // Firmware may have returned to stock under us without a transport reset.
    Replay drift;
    assert(drift.send(1)); drift.refresh(); drift.write(10,0); drift.refresh();
    drift.c.wake();
    drift.data[PbmChargeLimit]=kEldenFccStockUA;
    drift.refresh();
    assert(drift.c.mismatch && !drift.c.observedHold && !drift.b.queued);
    drift.now+=10001;
    drift.refresh();
    drift.write(10,0);
    drift.refresh();
    assert(drift.c.observedHold && !drift.c.mismatch);
    puts("PASS 5/60 s sampling, oldest control data, ACK mismatch, hold and restore readback retries");
}
