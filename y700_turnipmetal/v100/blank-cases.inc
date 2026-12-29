// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Run the generated internal copyLoop, real queue and actual park and wake
// handlers. The simulated DPU controls only the outcome of the latch.
static void blankCases() {
    enum { parked, held, removed, stopped, midFence, midPark, latch };
    for (int scenario : {parked,held,removed,stopped,midFence,midPark,latch}) {
        NativeGopDisplay d;
        gCopyThreads=1;
        d.fTables->init();
        d.fRefreshPolicy=kRefreshOff;
        d.mode=scenario==held ? NativeGopDisplay::kWakeBusy : 0;
        uint32_t front[16]{}, pixels[16]{};
        const RowSource a{reinterpret_cast<uint8_t *>(pixels),16,4,4,kFormatBGRA};
        const RowSource b=a, c=a;
        RowSource tile=a;
        tile.format=kFormatBGRALossless;
        d.fVideo={4,4,16};
        d.fScanout=reinterpret_cast<uint8_t *>(front);
        slotEvent=&d.fSlot;
        d.allowBoot=scenario!=held && scenario!=stopped && scenario!=latch && scenario!=midPark;
        auto submit=[&](const RowSource *s) {
            SwapLayers layer{};
            layer.mask=1;
            layer.surface[0]=s;
            LayerChange change{};
            auto j=d.fPipe.swapJob(layer,false,0,true,&change);
            const auto admission=admitSwap(d.fSlot,d.fBusy,j,change,kDeferAlways);
            assert(admission.hadJob && admission.waitSerial==j.serial);
            if (admission.offer==Offer::Merged) d.releaseJob(admission.displaced);
            if (d.flights.empty()) d.fWaitSerial=j.serial;
            d.flights.push({nullptr,0,j.serial,0});
            d.fPipe.pending=true;
        };
        submit(&a);
        unsigned step=0;
        idle=[&] {
            assert(++step<=5 && !(d.fShotEpoch&1));
            if (step==1) {
                d.jobDoneAction(&d,nullptr,0);
                assert(d.complete==1 && d.shown==&a && d.reads==1);
                if (scenario==midFence) {
                    d.sleepAtFence=true;
                    submit(&b);
                    return;
                }
                d.wakeWhileParking=scenario==midPark;
                d.blankTransition(false);
                assert(d.panelDark() && !d.fPipe.refreshLeft);
                submit(scenario==latch ? &tile : &b);
                if (scenario==parked || scenario==removed) submit(scenario==removed?nullptr:&c);
                return;
            }
            if (scenario==midPark) {
                assert(step==2 && !d.panelDark() && d.shown==&b && d.fDoneSerial==2);
                assert(!d.fBlankReplay && !d.fBlankBlocked && d.boots==1 && d.reads==2);
                d.jobDoneAction(&d,nullptr,0);
                assert(d.complete==2 && d.released==2);
                d.fCopyStop=true;
                return;
            }
            if (scenario==midFence) {
                d.jobDoneAction(&d,nullptr,0);
                if (step==2) {
                    assert(d.panelDark() && !d.shown && d.complete==2 && d.reads==2 && d.boots==1);
                    d.blankTransition(true);
                    Job replay{},old{};
                    assert(d.wakeSnapshot(replay) && replay.base==&b);
                    assert(offer(d.fSlot,replay,&old)==Offer::Taken);
                } else {
                    assert(step==3 && d.shown==&b && d.reads==3 && d.released==3);
                    d.fCopyStop=true;
                }
                return;
            }
            if (scenario==latch) {
                if (step==2) {
                    assert(d.shown==&a && d.fBlankBlocked && d.fSlot.busy);
                    d.blankTransition(true);
                } else if (step==3) {
                    assert(d.shown==&a && d.fBootPending && d.fBlankBlocked && d.fBusy.serial==2);
                    assert(d.fDoneSerial==1 && d.released==1);
                    submit(&c);
                    d.allowBoot=true;
                    d.resumeOnVbl();
                } else if (step==4) {
                    assert(!d.shown && !d.fBootPending && d.fBlankBlocked && d.fBusy.serial==2);
                    assert(d.fDoneSerial==1 && d.released==1);
                    d.resumeOnVbl();
                } else {
                    d.jobDoneAction(&d,nullptr,0);
                    assert(d.complete==3 && d.shown==&c && d.released==3 && !d.fBlankBlocked);
                    d.fCopyStop=true;
                }
                return;
            }
            if (step==2) {
                const auto prior=slotWakeups;
                for (unsigned tick=0;tick<240;++tick) d.resumeOnVbl();
                assert(d.boots==1 && d.reads==1 && slotWakeups==prior);
                Job fresh{};
                assert(!d.wakeSnapshot(fresh));
                d.jobDoneAction(&d,nullptr,0);
                if (scenario==held || scenario==stopped) {
                    assert(d.fBlankBlocked && d.fDoneSerial==1 && d.complete==1 && d.released==1);
                    assert(d.shown==&a && d.fSlot.busy);
                    if (scenario==stopped) { d.fCopyStop=true; return; }
                    submit(&c);
                    d.blankTransition(true);
                    assert(d.wakeSnapshot(fresh) && !fresh.serial);
                } else {
                    assert(!d.fBlankBlocked && !d.shown && d.fDoneSerial==3 && d.complete==3 && d.released==3);
                    d.blankTransition(true);
                    assert(d.wakeSnapshot(fresh) && fresh.serial==4 && fresh.kind==Job::kFull);
                    assert(fresh.base==(scenario==parked ? &c : nullptr));
                    Job displaced{};
                    assert(offer(d.fSlot,fresh,&displaced)==Offer::Taken);
                }
                return;
            }
            if (scenario==held && step==3) {
                // The wake fence was not ready. A completion callback and a
                // newer frame can coalesce, but neither is a lit VBL edge.
                assert(d.fBlankBlocked && d.fBlankReplay && d.fBusy.serial==3 && d.shown==&a);
                assert(d.fDoneSerial==1 && d.complete==1 && d.reads==2);
                d.jobDoneAction(&d,nullptr,0);
                submit(&b);
                return;
            }
            if (scenario==held && step==4) {
                assert(d.fBlankBlocked && d.fDoneSerial==1 && d.fBusy.serial==3 && d.reads==2);
                d.resumeOnVbl();
                return;
            }
            d.jobDoneAction(&d,nullptr,0);
            assert(!d.fBlankBlocked && !d.fBlankReplay && !d.fBusy.serial && !d.fSlot.busy);
            assert(d.fDoneSerial==4 && d.released==4 && !d.fUnfinished);
            if (scenario==held) assert(d.complete==4 && d.shown==&b && d.reads==3);
            if (scenario==parked) assert(d.shown==&c && d.reads==2);
            if (scenario==removed) {
                assert(!d.shown && d.fPanel.current);
                for (auto pixel : front) assert(pixel==kBlack);
            }
            d.fCopyStop=true;
        };
        d.copyLoop();
        if (scenario==stopped) assert(d.fDoneSerial==1 && d.complete==1);
        d.stopCopies();
        assert(live.empty());
        idle={};
        slotEvent=nullptr;
        gCopyThreads=6;
    }
    puts("PASS FC parked and refused swaps, 240 dark ticks, VBL-only replay, merged references, black, stop, power races and delayed latch");
}
