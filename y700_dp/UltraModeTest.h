// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once

// Exercise the real EDID parser, training model, menu and subsequent HPD
// revalidation. No opaque EDID from a user or connection to a device.
static void testUltraY700() {
    using namespace sm8750dp;
    using namespace erhaidpext;
    constexpr DpLink hbr3{kDpHbr3Khz,4}, hbr2{kDpHbr2Khz,4}, two{kDpHbr3Khz,2};
    auto read=[](const auto &wire,DpLink link) {
        EdidInfo e{};
        CHECK(parseEdid(wire.data(),wire.size(),e)==EdidStatus::Ok);
        y700dp::filterModes(e,link);
        return buildDpExternalModes(e,link,DpPixelFormat::Rgb8);
    };
    auto find=[](const DpExternalModes &list,unsigned width,unsigned hz){
        for(size_t i=0;i<list.count;i++){
            const auto t=y700dp::entry(list.modes[i],list.timingId(i));
            if(t.width==width && t.refreshHz==hz)return t;
        }
        return Timing{};
    };
    auto wire=[](Block b){
        seal(b.data());
        return wireEdid({baseBlock(k1080p60,1),b});
    };
    const auto uhd=wire({2,3,17,0,0x4c,93,94,95,96,97,103,104,105,106,107,114,116});
    const auto modes=read(uhd,hbr2);
    CHECK(modes.count==7 && y700dp::select(modes)==modes.modes);
    for(unsigned hz:{24u,25u,30u,48u,50u,60u}){
        auto t=find(modes,3840,hz);
        CHECK(t.id && t.height==2160 && t.pixelHz==(hz<=30?297000000u:594000000u));
        CHECK(t.hsync==88 && t.vsync==10 && t.vfp==8 && t.vbp==72);
        CHECK(t.hfp==(hz==24 || hz==48?1276u:hz==25 || hz==50?1056u:176u));
        CHECK(wideBus(t) && !doubleBuffered(t.width,t.height) && rgb565(t.width,t.height));
        CHECK(scanoutPitch(t.width,t.height)==7680 && busTiming(t).pixelHz==t.pixelHz/2);
        CHECK(y700dp::select(modes,t));
    }
    const auto narrowed=read(uhd,two);
    CHECK(narrowed.count==4 && !find(narrowed,3840,60).id && find(narrowed,3840,30).id);
    CHECK(read(wire({2,3,7,0,0xe2,0x0e,97}),hbr3).count==1); // Y420-only
    CHECK(read(wire({2,3,8,0,0x43,98,117,118}),hbr3).count==1); // DCI / UHD >60
    auto detail=displayIdTimingBlock(false);
    detail[1]=0x12;
    detail[3]=0;
    detail[2]=63;
    detail[7]=60;
    for(unsigned i=0;i<3;i++){
        const uint32_t raw=(i==0?80566:i==1?97268:105373)-1;
        auto *d=detail.data()+8+20*i;
        if(i)std::copy_n(detail.data()+8,20,d);
        d[0]=uint8_t(raw);d[1]=uint8_t(raw>>8);d[2]=uint8_t(raw>>16);
        d[14]=i?49:40;
    }
    sealDisplayId(detail);
    const auto high=wireEdid({baseBlock(k1080p60,1),detail});
    const auto highMenu=read(high,hbr3);
    CHECK(highMenu.count==3 && find(highMenu,2560,200).pixelHz==805660000 &&
          find(highMenu,2560,240).pixelHz==972680000 && !find(highMenu,2560,260).id);
    CHECK(read(high,hbr2).count==1 && read(high,two).count==1);
    EdidInfo odd{};
    auto t=k4k60Cta;
    t.hSyncWidth++;
    odd.modes[odd.modeCount++]={t,0,true};
    t=k4k60Cta;
    t.hBlank++;
    odd.modes[odd.modeCount++]={t,0,true};
    odd.modes[odd.modeCount++]={k4k60Cta,0,false};
    y700dp::filterModes(odd,hbr3);
    CHECK(odd.modeCount==0);
    for(bool big:{false,true}){
        DpHotplug hp;
        HotplugSink sink{{hbr3},{hbr3},{hbr3},{hbr3}};
        sink.caps[1]=0x1e;
        sink.edid=big?uhd:high;
        CHECK(hp.hpd(sink,true,false,4)==Hotplug::Active && hp.probe().active==1000);
        const auto req=find(hp.modes(),big?3840:2560,big?60:240);
        CHECK(req.id);
        hp.hpd(sink,false,false,0);
        hp.requested=req;
        CHECK(hp.hpd(sink,true,false,4)==Hotplug::Active && hp.probe().active==req.id);
        CHECK(sink.runningMode.pixelHz==req.pixelHz);
        hp.hpd(sink,false,false,0);
        sink.failStream=true;
        CHECK(hp.hpd(sink,true,false,4)==Hotplug::StreamFailed);
        checkParked(hp,sink);
        hp.hpd(sink,false,false,0);
        sink.failStream=false;
        hp.requested={};
        CHECK(hp.hpd(sink,true,false,4)==Hotplug::Active && hp.probe().active==1000);
        hp.hpd(sink,false,false,0);
        checkParked(hp,sink);
    }
    EdidInfo many{};
    for(unsigned i=0;i<19;i++){
        auto t=k1080p60;
        t.pixelKhz+=5000*(i+1);
        many.modes[many.modeCount++]={t,0,true};
    }
    many.modes[many.modeCount++]={k4k60Cta,97,true};
    many.modes[many.modeCount++]={{972680,2560,160,48,32,1440,50,3,5,true,false},0,true};
    many.modes[many.modeCount++]={k1080p60,16,true};
    y700dp::filterModes(many,hbr3);
    auto full=buildDpExternalModes(many,hbr3,DpPixelFormat::Rgb8);
    CHECK(full.count==16 && y700dp::select(full)==full.modes && find(full,3840,60).id &&
          find(full,2560,240).id);
    puts("Y700 DP: QHD200/240 and UHD24/25/30/48/50/60; RGB-only, retrain, fallback and 16-mode pressure");
}
