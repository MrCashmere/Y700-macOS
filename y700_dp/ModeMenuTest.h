// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include <DisplayCopy.h>

static void testMenuY700() {
    using namespace sm8750dp;
    using namespace erhaidpext;
    constexpr DpLink link{kDpHbr3Khz,4};
    const DpTiming q60{241700,2560,160,48,32,1440,41,3,5,true,false};
    const DpTiming q120{486330,2560,160,32,64,1440,50,3,5,true,false};
    const DpTiming q144{580080,2560,160,48,32,1440,41,3,5,true,false};
    const DpTiming q200{805660,2560,160,48,32,1440,41,3,5,true,false};
    const DpTiming q240{972680,2560,160,48,32,1440,50,3,5,true,false};
    const DpTiming q260{1053730,2560,160,48,32,1440,50,3,5,true,false};
    const DpTiming hd240{594000,1920,280,48,32,1080,45,7,5,true,true};
    EdidInfo edid{};
    // Replay the eight parsed raster timings in sink order without EDID identifiers.
    for (const auto &t:{q60,q120,q144})
        edid.modes[edid.modeCount++]={t,0,true};
    edid.modes[edid.modeCount++]={k1080p60,16,true};
    for (const auto &t:{q200,q240,hd240,q260})
        edid.modes[edid.modeCount++]={t,0,true};
    auto uhd=edid;
    uhd.modes[uhd.modeCount++]={k4k60Cta,0,true};
    y700dp::filterModes(uhd);
    y700dp::filterModes(edid);
    CHECK(edid.modeCount==7 && uhd.modeCount==edid.modeCount+1);
    const auto modes=buildDpExternalModes(edid,link,DpPixelFormat::Rgb8);
    CHECK(modes.count==7 && y700dp::select(modes)==modes.modes);
    Catalog full{};
    CHECK(y700dp::catalog(full,modes,1000) && full.count==7);
    CHECK(full.minHz()==60 && full.maxHz()==240 && !full.find(999));
    CHECK(full.find(1002) && full.find(1002)->hsync==64 && full.find(1002)->hfp==32);
    CHECK(full.find(1003) && full.find(1003)->refreshHz==144 && full.find(1003)->polarity==1);
    CHECK(full.find(1004) && full.find(1004)->refreshHz==200 && full.find(1004)->pixelHz==805660000);
    CHECK(full.find(1005) && full.find(1005)->refreshHz==240 && full.find(1005)->pixelHz==972680000);
    CHECK(full.find(1006) && full.find(1006)->refreshHz==240 && full.find(1006)->width==1920);
    if (!full.find(1002) || !full.find(1003)) return;
    const auto narrow=buildDpExternalModes(edid,{kDpHbr3Khz,2},DpPixelFormat::Rgb8);
    CHECK(narrow.count==3 && y700dp::select(narrow,*full.find(1002)));
    CHECK(!y700dp::select(narrow,*full.find(1003)));
    auto wrong=*full.find(1003);
    wrong.hfp++;wrong.hbp--;
    CHECK(!y700dp::select(modes,wrong));
    y700dp::Menu state{};
    CHECK(!state.queue(0,1000));
    state.finish(full,true);
    const auto serial=state.live.generation;
    for (unsigned i=1;i<full.count;++i) {
        const auto &t=full.items[i];
        CHECK(!state.queue(serial+1,t.id) && state.queue(serial,t.id));
        CHECK(!state.queue(serial,t.id) && !state.permit(serial,full.activeId,true));
        const auto requested=state.begin(false);
        CHECK(state.busy && requested==t && y700dp::select(modes,requested)==&modes.modes[i]);
        full.activeId=t.id;
        state.finish(full,false);
        CHECK(!state.changing() && state.live.generation==serial);
        CHECK(state.permit(serial,t.id,i==6) && !state.permit(serial,t.id,i!=6));
    }
    // Failed high mode: re-enumerate without it until a physical reconnect.
    Catalog fallback=full;
    fallback.activeId=1000;
    state.finish(fallback,false,*full.find(1003));
    CHECK(!state.live.find(1003) && state.live.generation!=serial && !state.permit(serial,1000,true));
    CHECK(!state.queue(state.live.generation,1003));
    state.finish(full,true);
    CHECK(state.live.count==7 && state.queue(state.live.generation,1003));
    CHECK(!state.begin(true).id);
    Catalog empty{};
    state.finish(empty,true);
    CHECK(!state.permit(state.live.generation,1000,true));
    // New EDID on mode set cannot silently reuse an old ID.
    DpHotplug hp;
    HotplugSink sink{{{kDpHbr3Khz,4}},{{kDpHbr3Khz,4}},{{kDpHbr3Khz,4}}};
    sink.caps[1]=0x1e;
    auto b=baseBlock(q60,1);
    putDtd(b,72,q120);putDtd(b,90,q144);seal(b.data());
    Block cta{2,3,10,0,0x45,16,4,31,63,64};seal(cta.data());
    sink.edid=wireEdid({b,cta});
    CHECK(hp.hpd(sink,true,false,4)==Hotplug::Active && hp.probe().active==1000);
    Catalog confirmed{};
    CHECK(y700dp::catalog(confirmed,hp.modes(),hp.probe().active) && confirmed.count==8);
    const auto want=confirmed.find(1003);
    CHECK(want && want->refreshHz==144);
    if (!want) return;
    hp.hpd(sink,false,false,0);
    hp.requested=*want;
    CHECK(hp.hpd(sink,true,false,4)==Hotplug::Active && sink.runningMode.pixelHz==580080000);
    hp.hpd(sink,false,false,0);
    sink.edid=wireEdid({baseBlock(k1080p60)});
    CHECK(hp.hpd(sink,true,false,4)==Hotplug::NoMode && hp.activations==2);
    checkParked(hp,sink);
    puts("Y700 menu: exact EDID, VICs, link budget, QHD60/120/144/200/240, FHD240, stale IDs and rollback exercised");
}

static void testCopyY700() {
    using namespace gopcompose;
    constexpr uint32_t width=2560,height=1440;
    constexpr uint64_t pitch=width*4,srcPitch=pitch+128;
    std::vector<uint8_t> source(height*srcPitch),dest(height*pitch+64,0xa5),ref=dest;
    for (size_t i=0;i<source.size();++i)source[i]=uint8_t(i*13u+i/251);
    RowSource src{source.data(),srcPitch,width,height,kFormatBGRA};
    auto test=[&](Rect r) {
        for (int y=r.y;y<r.bottom();++y) {
            CHECK(y700copy::linearRow(src,false,width,height,dest.data(),pitch,r,y,false,{}));
            memcpy(ref.data()+y*pitch+r.x*4,source.data()+y*srcPitch+r.x*4,r.w*4);
        }
        CHECK(dest==ref);
    };
    Rect whole{0,0,width,height};
    test(whole);
    for (auto &b:source)b^=0xff;
    test({1,1,64,64});test({2520,1439,40,1});test({0,0,1,1});
    CHECK(!y700copy::linearRow(src,false,width,height,dest.data(),pitch,whole,20,true,{8,20,3,1}));
    CHECK(!y700copy::linearRow(src,true,width,height,dest.data(),pitch,whole,0,false,{}));
    CHECK(!y700copy::linearRow(src,false,width,height,dest.data(),pitch,{2559,0,2,1},0,false,{}));
    src.format=kFormatRGhA;
    CHECK(!y700copy::linearRow(src,false,width,height,dest.data(),pitch,whole,0,false,{}));
    CHECK(dest==ref);
    CHECK(y700copy::adjacent(7,8) && !y700copy::adjacent(7,9) && !y700copy::adjacent(UINT64_MAX,0));
    CHECK(!y700copy::sampleFrame(true,false,false,17) && y700copy::sampleFrame(true,false,false,128));
    CHECK(y700copy::sampleFrame(true,true,true,7) && !y700copy::sampleFrame(false,true,true,128));
    puts("Y700 copy: QHD padded source, narrow regions, guard bytes and cursor exclusions exercised");
}
