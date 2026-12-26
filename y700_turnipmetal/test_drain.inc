// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// From an online link, check a healthy IRQ, a pending stop and a real
// post-drain training failure. Only the last may consume a retry.
    assert(dp.online && dp.bridge.starts==1);
    const auto checks=dp.bridge.checks;
    pan[20]|=0x80;
    publish();
    dp.run();
    assert(dp.online && dp.bridge.checks==checks+1 && dp.bridge.starts==1);
    assert(!dp.pending && !dp.retry.ticks);
    auto test=[&](const char *name) { return !strcmp(argv[1],name); };
#ifdef Y700_DOCK_SLEEP
#ifdef Y700_IDLE_TEST
    if (test("guard-producer") || test("guard-hub") || test("guard-usb") || test("guard-conflict")) {
        dockState=dockRunning;
        dockIdle=1;
        assert(wantDockIdle());
        pan[14]=pan[20]=0;
        publish();
        omitCallback=true;
        pan[14]=test("guard-usb") ? 1 : 3;
        pan[20]=test("guard-hub") ? 4 : 0x44;
        if (test("guard-conflict")) pan[18]=2;
        beforeCommit=pan;
        dp.run();
        assert(!beforeCommit && !dp.pending && !dp.guard && !y700_dock_users());
        const bool attached=test("guard-producer") || test("guard-hub");
        assert(wantDockIdle()==attached);
        dp.poll();
        dp.run();
        assert(dp.guard==attached && wantDockIdle()==attached);
        return 0;
    }
    if (test("guard-commit")) {
        assert(dp.guard && y700_dock_users()==DockDisplay);
        y700_dock_listen([] {
            if (!y700_dock_users()) { ++releases; late+=accepted; }
        });
        pan[14]=pan[20]=0;
        publish();
        pan[14]=3;
        pan[20]=0x44;
        atUnlock=pan;
        dp.run();
        assert(accepted && !atUnlock && dp.pending && !late);
        assert(!dp.guard && !y700_dock_users() && releases==1);
        dp.run();
        assert(dp.online && dp.guard && y700_dock_users()==DockDisplay && releases==1);
        return 0;
    }
#endif
    if (test("guard-epoch") || test("guard-rise") || test("guard-missed") || test("guard-reset")) {
        assert(dp.guard && dp.lease.lanes);
        if (test("guard-reset")) {
            y700_pan_reset();
            y700_port_status(1,0);
            dp.poll();
            dp.run();
            assert(!dp.guard && !dp.lease.lanes && !dp.dock.shared && !dp.pending);
            return 0;
        }
        pan[14]=pan[20]=0;
        publish();
        omitCallback=test("guard-missed");
        const bool rise=test("guard-rise") || omitCallback;
        if (rise) { pan[14]=3; pan[20]=0x44; }
        afterSnapshot=pan;
        dp.run();
        assert(!afterSnapshot && dp.pending && !dp.draining);
        if (!rise) assert(dp.lease.lanes && dp.online);
        assert(dp.guard);
        if (rise) {
            dp.run();
            assert(dp.guard && dp.online && dp.lease.lanes);
            return 0;
        }
        sm8750dpout::stuck=true;
        assert(dp.setPowerState(sm8750power::kOff,nullptr)>0);
        dp.run();
        assert(dp.guard && dp.draining && dp.sleepAck && !dp.acks);
        sm8750dpout::stuck=false;
        dp.run();
        assert(!dp.guard && !dp.draining && !dp.lease.lanes && !dp.dock.shared && dp.acks==1);
        return 0;
    }
#endif
    if (test("stop-low") || test("drain-low") || test("prepare-low")) {
        const auto ticket=loans.available();
        assert(ticket && loans.pin(ticket));
        dp.bridge.healthy=false;
        publish();
        pan[20]=4;
        if (test("drain-low")) {
            sm8750dpout::stuck=true;
            dp.run();
            assert(dp.draining && dp.pending);
            sm8750dpout::stuck=false;
            duringFsa=pan;
            fsaCall=1;
#ifdef Y700_DOCK_SLEEP
            ++fsaCall; // the dock worker first checks for a revoked lease
#endif
        } else if (test("stop-low")) duringStop=pan;
        else duringPrepare=pan;
        dp.run();
        assert(!duringFsa && !duringStop && !duringPrepare && dp.pending);
        assert(loans.available()==ticket && dp.bridge.starts==1);
        dp.run();
        assert(!dp.online && !dp.draining && dp.lease.lanes && loans.available()==ticket);
        assert(loans.unpin(ticket));
        return 0;
    }
    if (test("train-low")) {
        const auto ticket=loans.available();
        assert(ticket && loans.pin(ticket));
        dp.bridge.healthy=false;
        publish();
        pan[20]=4;
        duringTrain=pan;
        dp.run();
        assert(!duringTrain && dp.pending && dp.draining && dp.bridge.stopping);
        dp.run();
        dp.bridge.stopping=false;
        dp.run();
        assert(!dp.draining && !dp.online && dp.lease.lanes && loans.available()==ticket);
        pan[20]=0x44;
        publish();
        dp.run();
        assert(dp.online && loans.available()==ticket && loans.unpin(ticket));
        return 0;
    }
    const bool revoke=test("revoke") || test("revoke-high");
    if (test("mute") || test("low-high") || test("panel") || revoke) {
        const auto ticket=loans.available();
        assert(ticket && loans.pin(ticket));
        sm8750dpout::stuck=true;
#ifdef Y700_DOCK_SLEEP
        if (test("panel")) {
            dp.display.value=sm8750display::kOff;
            dp.displayChanged(&dp,dp.display.value);
        } else
#endif
        { pan[20]=4; publish(); }
        dp.run();
        assert(dp.draining && dp.pending && !dp.online);
        if (test("low-high")) { pan[20]=0x44; publish(); }
        if (revoke) {
            dp.poll(false);
            dp.poll(true);
            if (test("revoke-high")) { pan[20]=0x44; publish(); }
        }
        dp.run();
        sm8750dpout::stuck=false;
        dp.run();
        if (revoke) {
            assert(!loans.available() && dp.draining && loans.unpin(ticket));
            dp.run();
            assert(!dp.draining && loans.available() && loans.available()!=ticket);
        } else {
            assert(!dp.draining && dp.lease.lanes && loans.available()==ticket && dp.dock.shared);
            assert(dp.online==test("low-high") && loans.unpin(ticket));
        }
        return 0;
    }
    if (test("low-fail")) {
        dp.poll(false);
        dp.run();
        assert(!dp.dock.shared && !dp.lease.lanes);
        const auto opens=dp.dock.opens;
        dp.dock.failOpen=true;
        pan[20]=4;
        publish();
        dp.poll();
        for (unsigned i=0;i<=4;++i) {
            dp.run();
            assert(dp.draining && dp.dock.opens==opens+i+1 && !dp.dock.shared);
            dp.run();
            dp.dock.closeBlocked=false;
            dp.run();
            assert(!dp.draining && !dp.pending && dp.dock.opens==opens+i+1 && !dp.lease.lanes);
            assert(dp.retry.ticks==(i==4 ? 0u : 1u<<i));
            for (unsigned ticks=dp.retry.ticks;ticks;--ticks) dp.poll();
        }
        assert(!dp.pending && dp.retry.attempts==4);
        dp.dock.failOpen=false;
        publish();
        dp.run();
        assert(!dp.online && dp.dock.shared && !dp.retry.attempts && loans.available());
        return 0;
    }
    if (test("ack-event")) {
        sm8750dpout::stuck=true;
        assert(dp.setPowerState(sm8750power::kOff,nullptr)>0);
        pan[20]=4;
        afterSnapshot=pan;
        dp.run();
        assert(!afterSnapshot && dp.pending);
        assert(dp.draining && dp.sleepAck && !dp.acks && !dp.online && dp.lease.lanes);
        dp.run();
        assert(dp.sleepAck && !dp.acks);
        sm8750dpout::stuck=false;
        dp.run();
        assert(!dp.draining && !dp.sleepAck && dp.acks==1 && !dp.online && !dp.lease.lanes);
        dp.setPowerState(sm8750power::kOn,nullptr);
        pan[20]=0x44;
        publish();
        dp.run();
        assert(dp.online && dp.acks==1 && !dp.pending);
        return 0;
    }
    if (test("wake")) {
        sm8750dpout::stuck=true;
        assert(dp.setPowerState(sm8750power::kOff,nullptr)>0);
        dp.run();
        assert(dp.draining && dp.sleepAck && !dp.acks);
        dp.setPowerState(sm8750power::kOn,nullptr);
        sm8750dpout::stuck=false;
        dp.run();
        assert(!dp.draining && dp.acks==1 && dp.pending);
        dp.run();
        assert(dp.online && !dp.pending && dp.acks==1);
        return 0;
    }
    if (test("close")) {
        const auto held=loans.available();
        assert(held && loans.pin(held));
        dp.dock.failPrepare=true;
        dp.bridge.healthy=false;
        publish();
        for (unsigned i=0;i<6;++i) {
            dp.run();
            assert(dp.draining && !loans.available() && !dp.retry.attempts && dp.bridge.starts==1);
        }
        assert(loans.unpin(held));
        dp.dock.failPrepare=false;
        dp.run();
        assert(!dp.draining && !dp.pending && dp.retry.ticks==1 && dp.bridge.starts==1);
        dp.poll();
        dp.run();
        assert(dp.online && dp.bridge.starts==2 && loans.available()!=held && !dp.retry.attempts);
        return 0;
    }
    if (test("mode") || test("obsolete") || test("fallback") || test("exhaust")) {
        auto old=loans.available();
        assert(old && loans.pin(old));
        const auto serial=dp.menu.live.generation;
        assert(dp.menu.queue(serial,1001));
        dp.signal();
        sm8750dpout::stuck=true;
        for (unsigned i=0;i<5;++i) {
            dp.run();
            assert(dp.draining && dp.pending && !dp.online && dp.bridge.starts==1);
            assert(dp.menu.changing() && dp.menu.live.generation==serial && loans.available()==old);
            assert(dp.poll()==dp.kIOReturnBusy && !dp.menu.queue(serial,1000));
        }
        sm8750dpout::stuck=false;
        if (test("obsolete")) {
            assert(loans.unpin(old));
            dp.invalidate();
            dp.run();
            assert(dp.online && !dp.bridge.order[1] && dp.menu.live.activeId==1000);
            assert(dp.menu.live.generation!=serial && !dp.menu.changing() && loans.available()!=old);
            return 0;
        }
        if (test("fallback") || test("exhaust")) dp.bridge.fail=dp.bridge.delayFailure=true;
        dp.run();
        assert(dp.bridge.starts==2 && dp.bridge.order[1]==1001 && loans.available()==old);
        if (test("fallback") || test("exhaust")) {
            assert(dp.draining && dp.menu.changing());
            dp.bridge.stopping=false;
            dp.run();
            assert(dp.draining && dp.menu.changing() && dp.bridge.starts==3 && dp.bridge.order[2]==1000);
            dp.bridge.stopping=false;
            dp.bridge.fail=test("exhaust");
            dp.run();
            if (test("exhaust")) {
                assert(dp.draining && dp.menu.changing() && dp.bridge.starts==4 && !dp.bridge.order[3]);
                dp.bridge.stopping=dp.bridge.fail=false;
                dp.run();
                assert(!dp.draining && !dp.pending && dp.bridge.starts==4 && dp.retry.ticks==1);
                assert(!dp.menu.changing() && !dp.online && loans.unpin(old));
                return 0;
            }
            assert(dp.bridge.starts==4 && !dp.bridge.order[3] && dp.menu.live.activeId==1000);
            assert(!dp.menu.live.find(1001) && !dp.retry.attempts);
        } else assert(dp.menu.live.activeId==1001);
        assert(dp.online && !dp.draining && !dp.menu.changing() && !dp.pending);
        assert(loans.available()==old && loans.unpin(old));
        return 0;
    }
    if (test("retry") || test("terminal") || test("report")) {
        dp.bridge.healthy=false;
        dp.bridge.fail=dp.bridge.delayFailure=true;
        dp.bridge.retry=!test("terminal");
        publish();
        for (unsigned attempt=0;attempt<=4;++attempt) {
            dp.run();
            assert(dp.bridge.starts==2+attempt && dp.draining && !dp.online);
            for (unsigned i=0;i<6;++i) {
                assert(dp.pending && dp.retry.attempts==attempt && !dp.retry.ticks);
                dp.run();
            }
            if (test("report")) {
                dp.bridge.fail=false;
                publish();
                dp.run();
                assert(dp.pending && dp.draining && !dp.retry.attempts);
            }
            dp.bridge.stopping=false;
            dp.run();
            if (test("report")) {
                assert(!dp.draining && dp.online && dp.bridge.starts==3 && !dp.retry.attempts);
                return 0;
            }
            assert(!dp.draining && !dp.online && !dp.pending && dp.bridge.starts==2+attempt);
            if (test("terminal") || attempt==4) {
                for (unsigned i=0;i<20;++i) dp.poll();
                assert(!dp.pending && !dp.retry.ticks && dp.retry.attempts==attempt);
                dp.bridge.fail=false;
                publish();
                dp.run();
                assert(dp.online && !dp.retry.attempts && dp.bridge.starts==3+attempt);
                return 0;
            }
            const unsigned ticks=1u<<attempt;
            assert(dp.retry.ticks==ticks && dp.retry.attempts==attempt+1);
            for (unsigned i=0;i<ticks;++i) {
                dp.poll();
                assert(dp.pending==(i+1==ticks));
            }
        }
        assert(false);
    }
    assert(test("irq"));
    sm8750dpout::stuck=true;
    dp.bridge.healthy=false;
    publish();
    dp.run();
    for (unsigned i=0;i<8;++i) {
        if (i==4) {
            sm8750dpout::stuck=false;
            dp.bridge.stopping=true; // DPU is idle, transport still owns the link
        }
        assert(dp.draining && dp.pending && dp.lease.lanes && !dp.online);
        assert(!dp.retry.attempts && !dp.retry.ticks && dp.bridge.starts==1);
        dp.run();
    }
    dp.bridge.stopping=false;
    dp.bridge.fail=true;
    dp.run();
    assert(!dp.draining && !dp.online && dp.retry.ticks==1 && dp.bridge.starts==2);
    dp.bridge.fail=false;
    dp.poll();
    dp.run();
    assert(dp.online && dp.bridge.starts==3 && !dp.retry.attempts && !dp.retry.ticks);
    puts("PASS healthy IRQ, eight drain passes preserve the first retrain attempt");
