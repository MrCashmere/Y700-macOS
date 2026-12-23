// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// End-to-end test of the service's wire values and the actual HID entry
// points. Derive SPI points from visible pixels independently of the driver.
#pragma once
static Finger fingerAt(int angle,int x,int y,int w,int h,uint8_t id=1) {
    const int left=((angle%180?3040:1904)-w)/2;
    const int top=((angle%180?1904:3040)-h)/2;
    x+=left;y+=top;
    switch(angle) {
        case 0:return {id,0,x,y};
        case 90:return {id,0,y,3039-x};
        case 180:return {id,0,1903-x,3039-y};
        default:return {id,0,1903-y,x};
    }
}
// Decode the first report made by the native slot router using the same
// dimensions as the board-patched Nt36536.o. Check the final HID axes.
static Pos firstHid(Finger f) {
    erhaitouch::NativeRouter state{};
    erhaitouch::NativeOut out{};
    erhaitouch::NativeContact c{f.id,bool(f.palm),f.x,f.y};
    erhaitouch::nativeUpdate(state,&c,1,1904,3040,out);
    const auto *r=out.report[0];
    assert(out.count==1 && r[0]==1 && r[1]==7 && r[2]==1);
    return {uint16_t(r[3]|r[4]<<8),uint16_t(r[5]|r[6]<<8)};
}
static void testDirectAxes() {
    auto set=[](uint64_t word){assert(!y7_configure(instance,word));};
    auto lift=[](){y7_contacts(instance,nullptr,0);assert(!down && !liveBuffers && !rawCount);};
    auto send=[](Finger f){y7_contacts(instance,&f,1);assert(!liveBuffers);};
    for(int angle:{0,90,180,270})for(int mode:{1,2})for(int shape:{0,1,2}) {
        const bool sideways=angle%180!=0;
        const int w=sideways?3040:1904,h=sideways?1904:3040;
        // Full panel, 16:9 letterbox, then 1:2 pillarbox.
        const int width=shape==2?h/2:w, height=shape==1?(sideways?1710:1070):h;
        const Y7Layout layout={0,0,shape==2?720.:1920.,shape==2?1440.:1080.,1080,angle,1};
        const uint64_t view=y7calibratedView(layout,mode,shape==0);
        const uint64_t tag=(UINT64_C(0x5960)+mode*4+angle/90)<<48;
        assert(validView(view) && directMode(view)==unsigned(mode));
        assert(y7_configure(instance,tag)!=0);
        const unsigned pw=w,ph=h;
        for(auto r:{Y7Rect{0,0,ph,pw},Y7Rect{0,0,pw,ph-1},Y7Rect{1,1,pw-1,ph-1},
                    Y7Rect{pw/2-1,0,pw/2+1,ph}})
            assert(y7_configure(instance,tag|(y7pack(r)-Y7_TAG))!=0);
        set(view);
        set(Y7_TAG); // no keyboard: do not pick up the default 270-degree panel angle
        auto point=[&](int x,int y){return fingerAt(angle,x,y,width,height);};
        for(int i=0;i<=4;i++)for(int j=0;j<=4;j++) {
            const int x=i*(width-1)/4,y=j*(height-1)/4;
            send(point(x,y));
            assert(rawCount==1 && !down && direct[0].id==1);
            auto p=firstHid(direct[0]);
            const bool reverse=mode==2 && sideways;
            const int dx=int(p.x)-(reverse?width-1-x:x)*32767/(width-1);
            const int dy=int(p.y)-(reverse?height-1-y:y)*32767/(height-1);
            // Rounding at the stretched panel and the final SPI encoding.
            assert(dx>=-20 && dx<=20 && dy>=-20 && dy<=20);
            if(!x || x==width-1)assert(!dx);
            if(!y || y==height-1)assert(!dy);
            lift();
        }
        if(shape) {
            auto outside=shape==1?point(width/2,-1):point(-1,height/2);
            send(outside);assert(!rawCount);
            send(point(width/2,height/2));assert(!rawCount);
            lift();
            send(point(width/2,height/2));send(outside);
            assert(rawCount==1);
            const auto p=firstHid(direct[0]);
            assert((shape==1?p.y:p.x)==(mode==2 && sideways?32767:0));
            lift();
        }
        const Y7Rect keys={380,476,1140,714};
        // Even a fresh 270-degree request cannot convert a mirror tap.
        set(panelRequest(y7pack(keys),1,0));
        assert(!geometry);
        for(int y:{height/3,5*height/8}) {
            auto key=point(width/2,y);
            send(key);
            assert(rawCount==1 && !down && !router.converted);
            set(Y7_VIEW_CLEAR);
            send(key);assert(!rawCount && !down);
            lift();
            set(view);
        }
        set(Y7_TAG);set(view);
        auto old=point(width/3,height/3);
        send(old);assert(rawCount==1);
        const auto previous=native;
        set(y7calibratedView(layout,3-mode,shape==0));
        send(old);
        assert(!rawCount && native.cancels==previous.cancels+1 && native.ups==previous.ups);
        send(old);assert(!rawCount);
        lift();
        tick+=Y7_TTL_NS;
        send(old);
        assert(rawCount==1 && direct[0].x==old.x && direct[0].y==old.y);
        lift();
        set(Y7_VIEW_CLEAR);
    }
    puts("PASS mirror direct HID axes: both directions, four angles, full and cropped, keyboard, switch and expiry");
}
static void testKeyboardReports() {
    const auto frame=y7frame("{{380,238},{760,238}}");
    assert(frame==y7pack({380,476,1140,714}));
    // R3.3 words are fixed at 270 degrees. The second point lies only
    // within the pre-rotation projection. Both send landscape coordinates.
    const auto visible=fingerAt(270,1040,1170,3040,1904);
    const auto shadow=fingerAt(270,1880,635,3040,1904);
    assert(inside(y7unpack(frame),landscape(raw(visible))));
    assert(!inside(y7unpack(frame),landscape(raw(shadow))) && inside(y7unpack(frame),raw(shadow)));
    assert(!y7_configure(instance,Y7_VIEW_CLEAR));
    for(int mode=0;mode<=8;mode++) {
        const auto word=panelRequest(frame,1,mode);
        assert(!y7_configure(instance,word));
        for(auto point:{visible,shadow}) {
            const auto before=routeCounts;
            const auto count=reports;
            y7_contacts(instance,&point,1);
            assert(routeCounts.ignored==before.ignored);
            if(mode==8) {
                assert(!down && rawCount==1 && reports==count);
                assert(routeCounts.keys==before.keys && routeCounts.direct==before.direct+1);
                y7_contacts(instance,nullptr,0);
                continue;
            }
            assert(rawCount==0 && down && reports==count+2);
            assert(routeCounts.keys==before.keys+1 && routeCounts.direct==before.direct);
            assert(currentMode==unsigned(mode) && currentTurns==3);
            // Independent formulas from 86415b0 NativeOutput::axes. No
            // coordinate tolerance, including the tablet mode conversion.
            const int u=point.y*32767/3039,v=32767-point.x*32767/1903;
            int ex=u,ey=v;
            if(mode%4==0){ex=32767-v;ey=u;}
            else if(mode%4==2){ex=v;ey=32767-u;}
            else if(mode%4==3){ex=32767-u;ey=32767-v;}
            if(mode>=4) {
                assert(length==10 && data[0]==1 && data[1]==0x11 && data[7]==0x20);
                ex=ex*33919/32767;
                ey=ey*23999/32767;
            } else assert(length==6 && data[0]==2 && data[1]==3);
            assert(data[2]+256*data[3]==ex && data[4]+256*data[5]==ey);
            y7_contacts(instance,nullptr,0);
            assert(!down && !liveBuffers && reports==count+4 && !data[1]);
            assert(data[2]+256*data[3]==ex && data[4]+256*data[5]==ey);
        }
    }
    // Stale rotated tags must disable the previous route. A fresh request
    // cannot convert an existing direct contact or restore a held drag.
    for(unsigned t=0x5948;t<=0x595f;t++){
        assert(!y7_configure(instance,panelRequest(frame,1,0)));
        assert(y7_configure(instance,(uint64_t(t)<<48)|(frame-Y7_TAG))!=0 && !geometry);
    }
    auto set=[](uint64_t word){assert(!y7_configure(instance,word));};
    auto send=[](Finger f){y7_contacts(instance,&f,1);assert(!liveBuffers);};
    auto lift=[](){y7_contacts(instance,nullptr,0);assert(!down && !liveBuffers && !rawCount);};
    const auto word=panelRequest(frame,1,0);
    set(word);
    send(visible);assert(down);
    auto before=reports;
    Finger next=shadow;next.id=2;
    set(panelRequest(frame,1,4));
    send(next);assert(down && length==10 && reports==before+4);
    instance[0x20f]=16;send(next);assert(!down && !rawCount);
    instance[0x20f]=0;send(next);assert(!down && !rawCount);
    lift();
    set(word);send(visible);assert(down);
    set(Y7_TAG);send(visible);assert(!down && !rawCount);
    set(word);send(visible);assert(!down && !rawCount);
    lift();
    send(visible);assert(down);
    const auto view=y7calibratedView({0,0,1920,1080,1080,270,1},1,0);
    set(view);send(visible);assert(!rawCount && !down && !geometry);
    set(Y7_VIEW_CLEAR);send(visible);assert(!rawCount && !down);
    lift();
    send(visible);assert(rawCount==1 && !down);
    set(word);send(visible);assert(rawCount==1 && !down);
    lift();
    send(visible);assert(down);lift();
    set(Y7_TAG);
    puts("PASS R3.3 keyboard HID modes 0..8, both regions, exact bytes, tip-up, pen and mirror handoff");
}

static void testTouchMap() {
    auto set=[](uint64_t word){assert(!y7_configure(instance,word));};
    auto lift=[](){y7_contacts(instance,nullptr,0);assert(!down && !liveBuffers && !rawCount);};
    auto send=[](Finger f){y7_contacts(instance,&f,1);assert(!liveBuffers);};
    for(unsigned tag=0;tag<65536;tag++)
        assert(viewTag(uint64_t(tag)<<48)==(tag>=0x5960 && tag<0x596c));
    for(auto r:{Y7Rect{0,0,1904,3040},Y7Rect{0,97,1904,3000},Y7Rect{1,1,1903,3039},
                Y7Rect{0,1500,1904,1540},Y7Rect{0,1600,1904,1440},Y7Rect{0,0,4095,4095}}) {
        assert(y7_configure(instance,Y7_VIEW_CLEAR|(y7pack(r)-Y7_TAG))!=0);
    }
    assert(y7_configure(instance,Y7_VIEW_CLEAR|(UINT64_C(1)<<48))!=0);
    for(int angle:{0,90,180,270})for(int mirror:{0,1}) {
        const int width=angle%180?3040:1904;
        const int height=mirror?(angle%180?1710:1070):(angle%180?1904:3040);
        const Y7Layout layout{0,0,mirror?1920.:width/2.,mirror?1080.:height/2.,
                              mirror?1080.:height/2.,angle,mirror};
        const auto view=y7viewport(layout);
        assert(validView(view) && (view!=Y7_VIEW_CLEAR)==mirror);
        set(view);
        set(Y7_TAG);
        auto point=[&](int x,int y){return fingerAt(angle,x,y,width,height);};
        for(int u:{0,1,2})for(int v:{0,1,2}) {
            send(point((width-1)*u/2,(height-1)*v/2));
            const int fullHeight=angle%180?1904:3040;
            auto expected=fingerAt(angle,(width-1)*u/2,(fullHeight-1)*v/2,width,fullHeight);
            assert(rawCount==1 && !down && direct[0].id==1);
            int dx=direct[0].x-expected.x,dy=direct[0].y-expected.y;
            assert(dx>=-1 && dx<=1 && dy>=-2 && dy<=2);
            lift();
        }
        if(mirror) {
            for(int y:{-1,height}){
                send(point(width/2,y));assert(!rawCount && !down);
                send(point(width/2,height/2));assert(!rawCount && !down);
                lift();
                send(point(width/2,height/2));assert(rawCount==1);
                send(point(width/2,y));assert(rawCount==1);
                assert(direct[0].x==0 || direct[0].x==1903 || direct[0].y==0 || direct[0].y==3039);
                lift();
            }
        }
        if(mirror) {
            // Both the pointer ABI and the pen comparison mode must remain
            // suppressed in all four mirror orientations, including mode 0.
            const auto frame=y7frame("{{380,238},{760,238}}");
            for(int mode=0;mode<8;mode++) {
                set(panelRequest(frame,1,mode));
                const auto count=reports;
                for(int x:{width/4+3,width/2,3*width/4-3})
                    for(int y:{height/2+3,5*height/8,3*height/4-3}) {
                        send(point(x,y));
                        assert(rawCount==1 && !down && reports==count);
                        lift();
                    }
            }
            set(view);tick+=100;
            set(Y7_TAG);send(point(100,-1));assert(!rawCount);
            lift();
            tick+=Y7_TTL_NS;
            send(point(100,-1));assert(rawCount==1);
            lift();
            // Reconnect while holding a direct touch. The old contact
            // cancels without an up/tap, a new ID can start immediately.
            auto old=point(width/2,height/2);
            send(old);
            const auto previous=native;
            set(view);
            Finger pair[]={old,point(100,100)};
            pair[1].id=2;
            y7_contacts(instance,pair,2);
            assert(native.cancels==previous.cancels+1 && native.ups==previous.ups);
            assert(!native.blocked && native.downs==previous.downs+1);
            assert(rawCount==1 && direct[0].id==2);
            set(Y7_VIEW_CLEAR);
            send(old);assert(!rawCount && !native.blocked && native.cancels==previous.cancels+2);
            send(old);assert(!rawCount);
            lift();
        }
        set(Y7_TAG);set(Y7_VIEW_CLEAR);
    }
    puts("PASS four directions with and without mirror, nine targets per layout, bar exclusion, direct cancellation and expiry");
    testDirectAxes();
    testKeyboardReports();
}
