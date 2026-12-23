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
static void testTouchMap() {
    auto set=[](uint64_t word){assert(!y7_configure(instance,word));};
    auto lift=[](){y7_contacts(instance,nullptr,0);assert(!down && !liveBuffers && !rawCount);};
    auto send=[](Finger f){y7_contacts(instance,&f,1);assert(!liveBuffers);};
    for(unsigned tag=0;tag<65536;tag++)
        assert(viewTag(uint64_t(tag)<<48)==(tag>=0x5960 && tag<0x5964));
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
}
