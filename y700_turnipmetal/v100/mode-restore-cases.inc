// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// One case per process; FC service, Menu, frame queries and GOP are compiled
// from the chosen stage. Only the attached monitor and training result are modeled.
template<class S> static int fcModeCase(S &dp,uint8_t *pan,const char *name) {
    using namespace sm8750dp;
    auto is=[&](const char *s){return std::strcmp(name,s)==0;};
    unsigned checks=0,errors=0;
    auto check=[&](bool result,const char *label){
        ++checks;if(!result){++errors;std::printf("mismatch %s: %s\n",name,label);}
    };
    const bool onlyDp=is("direct");
    auto publish=[&](){assert(sm8750_port_publish(pan,32)==2);dp.run();};
    if (onlyDp) { pan[14]=2;pan[20]=0x43;publish();assert(!dp.dock.shared); }
    EdidInfo edid{};
    for(uint8_t v:{16,93,94,95})edid.modes[edid.modeCount++]={edid_detail::vicTiming(v),v,true};
    const auto link=dp.bridge.trainedLink();
    y700dp::filterModes(edid,link);
    const auto modes=buildDpExternalModes(edid,link,DpPixelFormat::Rgb8);
    assert(modes.count==4);
    dp.bridge.trained=modes; dp.invalidate(); dp.signal(); dp.run();
    NativeGopDisplay<S> g;g.fExtDp=&dp;g.externalPlugPoll();
    assert(dp.menu.live.count==4 && dp.online && g.externalMode() && g.fDpAppliedTiming==1000);
    const auto before=*dp.menu.live.find(1001), demand=*dp.menu.live.find(1002);
    assert(before.width==3840 && before.height==2160 && before.refreshHz==24 && demand.refreshHz==25);
    assert(g.set_digital_out_mode(100,before.id)==0);dp.run();g.externalPlugPoll();
    assert(dp.online && g.fDpAppliedTiming==before.id && g.fRefreshHz==24);
    const auto serial=g.fCatalog.generation, base=dp.bridge.starts;
    const bool delayed=is("delayed") || is("reattach");
    // Test that the pending requested period cannot stay live in IOMFB.
    g.fVBLDue=123456;g.fCalibratedPeriodAbs=47;
    assert(g.set_digital_out_mode(100,demand.id)==0);
    check(!g.externalMode() && !g.fVBLDue && !g.fCalibratedPeriodAbs,"timing reset during request");
    dp.bridge.refused1=demand.id;
    if(is("both-fail"))dp.bridge.refused2=before.id;
    dp.bridge.delayFailure=delayed;
    dp.run();
    if(delayed) {
        for(unsigned n=0;n<3;++n) {
            check(dp.draining && dp.menu.changing() && dp.bridge.starts==base+1,"drain preserves attempt");
            check(!g.externalMode(),"no publication until stop confirmed");dp.run();
        }
        dp.bridge.stopping=dp.bridge.delayFailure=false;
        if(is("reattach")) {
            pan[14]=pan[20]=0;
            assert(sm8750_port_publish(pan,32)==2); dp.run();g.externalPlugPoll();
            check(!dp.online && !g.externalMode(),"no stale mode after detach");
            dp.bridge.refused1=0;pan[14]=3;pan[20]=0x44;publish();g.externalPlugPoll();
            check(dp.online && g.fDpAppliedTiming==1000 && dp.menu.live.generation!=serial,"new attach uses its own default");
            check(dp.bridge.starts==base+2 && dp.bridge.order[base+1]==0,"no previous timing on different connection");
            check(dp.menu.live.find(demand.id) && g.set_digital_out_mode(100,demand.id)==0,"demand valid again after real reattach");
            dp.run();g.externalPlugPoll();
            check(g.externalMode() && g.fDpAppliedTiming==demand.id,"new sink accepts the mode");
        } else dp.run();
    }
    if(!is("reattach")) {
        g.externalPlugPoll();
        const bool both=is("both-fail");
        check(dp.online && !dp.draining && !dp.pending,"stable mode selected");
        check(!dp.menu.live.find(demand.id) && !g.fCatalog.find(demand.id),"failed exact mode absent in both catalogues");
        check(dp.menu.live.generation!=serial && !dp.menu.queue(serial,before.id),"stale demand rejected after fallback");
        check(g.set_digital_out_mode(100,demand.id)!=0 && !dp.pending,"same demand not submitted again");
        if(!is("reuse-id")) {
            check(dp.bridge.starts==base+(both?3u:2u) && dp.bridge.order[base]==demand.id &&
                  dp.bridge.order[base+1]==before.id && (!both || dp.bridge.order[base+2]==0),
                  "ordered request -> previous once -> default only if needed");
            check(g.externalMode() && g.fDpAppliedTiming==(both?1000u:before.id) &&
                  g.fRefreshHz==(both?60u:24u) && g.fVideo.v_width==(both?1920u:3840u),"published actual restored raster");
        }
        if(is("reuse-id")) {
            // Live trained catalog changes while still attached; ID 1002 now
            // names UHD30, not the refused UHD25. Keep all unchanged refusals.
            dp.bridge.refused1=0;
            auto tmp=dp.bridge.trained.modes[2];dp.bridge.trained.modes[2]=dp.bridge.trained.modes[3];dp.bridge.trained.modes[3]=tmp;
            dp.signal();dp.run();g.externalPlugPoll();
            auto alt=g.fCatalog.find(demand.id);
            check(alt && alt->refreshHz==30,"new timing with recycled numeric ID is republished");
            bool accepted=g.set_digital_out_mode(100,demand.id)==0;
            check(accepted,"new timing at same ID can be requested");
            if(accepted){dp.run();g.externalPlugPoll();}
            check(accepted && g.fDpAppliedTiming==demand.id && g.fRefreshHz==30,"new distinct timing becomes live");
        } else {
            unsigned n=dp.bridge.starts;
            for(unsigned repeat=0;repeat<4;++repeat)g.externalPlugPoll();
            check(dp.bridge.starts==n && !dp.pending,"ordinary polls do not retrain rejected demand");
        }
    }
    std::printf("FC mode test %s: %s checks=%u mismatches=%u\n",name,errors?"MISMATCH":"PASS",checks,errors);
    return errors?1:0;
}
