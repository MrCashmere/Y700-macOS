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
        set(panelRequestForAngle(y7pack(keys),1,0,angle));
        if(angle) {
            // In the old pre-rotation shadow but outside the actual keyboard.
            send(point(width*(angle==90?3:angle==270?5:4)/8,height/3));
            assert(rawCount==1 && !down && inside(keys,raw(fingerAt(angle,
                   w*(angle==90?3:angle==270?5:4)/8,h/3,w,h))));
            lift();
        }
        auto key=point(width/2,5*height/8);
        send(key);
        assert(!rawCount && down && length==6 && currentTurns==unsigned(angle/90));
        assert(router.last.x>16200 && router.last.x<16600 &&
               router.last.y>20300 && router.last.y<20700);
        set(Y7_VIEW_CLEAR);send(key);assert(!rawCount && !down);
        lift();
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
    const auto frame=y7pack({380,476,1140,714});
    // Verify the final puck and stylus report bytes rather than just the
    // intermediate pointer coordinates. Use off-center keys to expose flips.
    for(int angle:{0,90,180,270})for(int mirror:{0,1}) {
        const int w=angle%180?3040:1904,h=angle%180?1904:3040;
        const int height=mirror?(angle%180?1710:1070):h;
        Y7Layout layout={0,0,mirror?1920.:w/2.,mirror?1080.:h/2.,mirror?1080.:h/2.,angle,mirror};
        assert(!y7_configure(instance,y7calibratedView(layout,mirror,0)));
        for(int requested=-1;requested<=8;requested++) {
            int mode=y7pointerMode(layout,requested>=0,requested);
            const bool nativeOnly=requested==8 || (requested<0 && !angle && !mirror);
            assert((mode==8)==nativeOnly);
            auto word=panelRequestForAngle(frame,1,mode,angle);
            assert(!y7_configure(instance,word));
            for(int x:{w*5/16,w*11/16})for(int y:{height*9/16,height*11/16}) {
                const auto before=routeCounts;
                const auto count=reports;
                Finger point=fingerAt(angle,x,y,w,height);
                y7_contacts(instance,&point,1);
                assert(routeCounts.ignored==before.ignored);
                if(nativeOnly) {
                    assert(!down && rawCount==1 && reports==count);
                    assert(routeCounts.keys==before.keys && routeCounts.direct==before.direct+1);
                    y7_contacts(instance,nullptr,0);
                    continue;
                }
                assert(rawCount==0 && down && reports==count+2);
                assert(routeCounts.keys==before.keys+1 && routeCounts.direct==before.direct);
                assert(currentMode==unsigned(mode) && currentTurns==unsigned(angle/90));
                const int u=x*32767/(w-1),v=y*32767/(height-1);
                int ex=u,ey=v;
                // Mode 0 uses physical panel axes. 1 uses the desktop;
                // 2 and 3 are fixed turns from desktop coordinates.
                if(mode%4==0) {
                    if(angle==90){ex=v;ey=32767-u;}
                    if(angle==180){ex=32767-u;ey=32767-v;}
                    if(angle==270){ex=32767-v;ey=u;}
                } else if(mode%4==2){ex=v;ey=32767-u;}
                else if(mode%4==3){ex=32767-u;ey=32767-v;}
                if(mode>=4) {
                    assert(length==10 && data[0]==1 && data[1]==0x11 && data[7]==0x20);
                    ex=ex*33919/32767;
                    ey=ey*23999/32767;
                } else assert(length==6 && data[0]==2 && data[1]==3);
                const int dx=data[2]+256*data[3]-ex,dy=data[4]+256*data[5]-ey;
                const int tolerance=mirror?12:2;
                assert(dx>=-tolerance && dx<=tolerance && dy>=-tolerance && dy<=tolerance);
                const auto x0=data[2],x1=data[3],y0=data[4],y1=data[5];
                y7_contacts(instance,nullptr,0);
                assert(!down && !liveBuffers && reports==count+4 && !data[1]);
                assert(data[2]==x0 && data[3]==x1 && data[4]==y0 && data[5]==y1);
            }
        }
        assert(!y7_configure(instance,Y7_TAG));
        assert(!y7_configure(instance,Y7_VIEW_CLEAR));
    }
    puts("PASS keyboard HID reports: defaults and overrides 0..8, four rotations, single panel and DP");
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
        // AppKit lower-left frame spanning x 25..75%, y 50..75% from top.
        char buf[100];
        snprintf(buf,sizeof buf,"{{%g,%g},{%g,%g}}",layout.width/4,layout.height/4,
                 layout.width/2,layout.height/4);
        auto panel=y7desktopFrame(layout,buf);
        auto word=panelRequestForAngle(panel,1,0,angle);
        set(word);
        for(int x:{width/4+3,width/2,3*width/4-3})
            for(int y:{height/2+3,5*height/8,3*height/4-3}) {
                send(point(x,y));
                assert(!rawCount && down && length==6 && currentTurns==unsigned(angle/90));
                const auto at=router.last;
                int dx=int(at.x)-x*32767/(width-1),dy=int(at.y)-y*32767/(height-1);
                assert(dx>=-11 && dx<=11 && dy>=-11 && dy<=11);
                auto physical=raw(fingerAt(angle,x,y,width,height));
                if(!mirror)assert(data[2]+256*data[3]==physical.x && data[4]+256*data[5]==physical.y);
                lift();
            }
        send(point(width/10,height/10));assert(rawCount==1 && !down);
        lift();
        if(angle) {
            // The raw SPI projection used to capture this unrelated touch
            // in both the single-screen and the original mirrored route.
            Finger outside=point(width*(angle==90?3:angle==270?5:4)/8,height/3);
            for(int mode=0;mode<8;mode++) {
                set(panelRequestForAngle(panel,1,mode,angle));
                unsigned count=reports;
                send(outside);
                assert(rawCount==1 && !down && inside(y7unpack(panel),raw(direct[0])));
                send(point(width/2,5*height/8)); // crossing a key must stay direct
                assert(rawCount==1 && !down && reports==count);
                lift();
            }
        }
        set(panelRequestForAngle(y7pack({380,700,Y7_W,Y7_H}),1,0,angle));
        send(point(width-1,height-1));assert(down && !rawCount);
        lift();
        set(word);
        auto key=point(width/2,5*height/8);
        send(key);assert(down);
        auto before=reports;
        key.id=2;
        set(panelRequestForAngle(panel,1,4,angle));
        send(key);assert(down && length==10 && reports==before+4);
        instance[0x20f]=16;send(key);assert(!down && !rawCount);
        instance[0x20f]=0;send(key);assert(!down && !rawCount);
        lift();
        set(word);send(key);assert(down);
        set(panelRequestForAngle(panel,1,0,(angle+90)%360));
        send(key);assert(!down && !rawCount);
        set(word);send(key);assert(!down && !rawCount);
        lift();
        if(mirror) {
            send(key);assert(down);
            set(Y7_VIEW_CLEAR);send(key);assert(!down && !rawCount);
            lift();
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
    puts("PASS four directions with and without mirror, nine targets per layout, bar exclusion, drag, HID handoff, rotation and expiry");
    testDirectAxes();
    testKeyboardReports();
}
