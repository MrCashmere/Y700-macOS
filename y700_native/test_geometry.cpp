// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Build with c++ -std=c++17 -Iy700_native y700_native/test_geometry.cpp
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <limits>
#define Y700_CROSS
#define CFSTR(s) (s)
using CFTypeRef=const void *;
static void CFRelease(CFTypeRef) {}
#include "client.h"
#include "../y700_builtin/PanelState.h"

static constexpr unsigned panel=23,dp=19;
static Y7Bounds inner={0,0,1520,952},outer={1520,0,1920,1080};
static unsigned primary=panel,mirrorSource;
static bool switchDuringRead;
static bool mirrors,asleep,enabled=true,switchControl,fail;
static const char *saved="{{461,357},{598,280}}";
static unsigned writes;
static uint64_t message;
unsigned CGMainDisplayID(){return primary;}
unsigned CGDisplayMirrorsDisplay(unsigned d){assert(d==panel);return mirrorSource;}
unsigned CGDisplayIsBuiltin(unsigned d){return d==panel;}
unsigned CGDisplayIsAsleep(unsigned d){assert(d==panel);return asleep;}
unsigned CGDisplayIsActive(unsigned d){return d==dp || (d==panel && !mirrorSource);}
unsigned CGDisplayIsInMirrorSet(unsigned d){assert(d==panel);return mirrors;}
Y7Bounds CGDisplayBounds(unsigned d){
    assert(d==panel || d==dp);
    if(switchDuringRead)mirrorSource=0;
    return d==panel?inner:outer;
}
unsigned long CFGetTypeID(CFTypeRef){return 1;}
unsigned long CFStringGetTypeID(){return 1;}
unsigned char CFStringGetCString(CFTypeRef v,char *out,long len,unsigned) {
    return snprintf(out,len,"%s",static_cast<const char *>(v))<len;
}
CFTypeRef CFNumberCreate(void*,int type,const void *p){assert(type==4);return p;}
unsigned char CFPreferencesGetAppBooleanValue(CFTypeRef key,CFTypeRef,unsigned char *valid) {
    if(valid)*valid=1;
    return !strcmp(static_cast<const char *>(key),"virtualKeyboardOnOff")?enabled:switchControl;
}
unsigned char CFPreferencesAppSynchronize(CFTypeRef){return 1;}
CFTypeRef CFPreferencesCopyAppValue(CFTypeRef,CFTypeRef){return saved;}
void *IOServiceMatching(const char *name){assert(!strcmp(name,"ErhaiTouchHID"));return &writes;}
unsigned IOServiceGetMatchingService(unsigned,void*){return 5;}
unsigned IOObjectRelease(unsigned d){assert(d==5);return 0;}
int IORegistryEntrySetCFProperty(unsigned d,CFTypeRef name,CFTypeRef v){
    assert(d==5 && !strcmp(static_cast<const char *>(name),"erhai-touch-rotation"));
    message=*static_cast<const uint64_t *>(v);
    writes++;
    return fail?1:0;
}

static void frameTests() {
    auto old=y7pack({461,315,1059,595});
    Y7Layout frame={0,0,1520,952,952,270,0};
    assert(y7visiblePanel(frame,old,461,315,598,280)==old);
    assert(y7visiblePanel(frame,old,480,330,598,280)==y7pack({480,330,1059,595}));
    assert(y7visiblePanel(frame,old,0,0,1520,952)==Y7_TAG);
    for(int angle:{0,90,180,270}) {
        Y7Layout d=frame;d.angle=angle;
        assert(y7visiblePanelOnScreen(d,old,0,0,1520,952,1)==(angle?old:Y7_TAG));
        assert(y7visiblePanelOnScreen(d,old,1100,315,420,280,1)==Y7_TAG);
        assert(y7visiblePanelOnScreen(d,y7pack({0,0,Y7_W,Y7_H}),0,0,1520,952,1)==Y7_TAG);
        d.mirrored=1;
        assert(y7visiblePanelOnScreen(d,old,0,0,1520,952,1)==Y7_TAG);
    }
    assert(y7visiblePanel(frame,old,1100,315,420,280)==Y7_TAG);
    assert(y7visiblePanel(frame,old,500,330,100,40)==Y7_TAG);
    assert(y7visiblePanel(frame,old,std::numeric_limits<double>::quiet_NaN(),315,598,280)==Y7_TAG);
    assert(y7visiblePanel({-760,90,760,476,952,90,0},old,-529.5,247.5,299,140)==old);
    assert(y7desktopFrame(frame,"{{1,1},{1518,950}}")==Y7_TAG);
    for(int angle:{0,90,180,270}){
        Y7Layout display={0,0,1920,1080,1080,angle,1};
        assert(y7mirrorAxes(display,3,1,0)==(angle!=0));
        assert(y7mirrorAxes(display,3,0,0)==0 && y7mirrorAxes(display,3,1,90)==0);
        for(int m:{0,1,2})assert(y7mirrorAxes(display,m,1,0)==(angle?m:0));
        display.mirrored=0;
        assert(y7mirrorAxes(display,1,1,0)==0);
    }
    assert(y7read(y7layout(panel,270))==old);
    assert(y7read(y7layout(dp,270))==Y7_TAG);
    assert(y7read(y7layout(0,270))==Y7_TAG);
    assert(y7read(y7layout(panel,-1))==Y7_TAG);
    asleep=true;
    assert(y7read(y7layout(panel,270))==Y7_TAG);
    asleep=false;
    switchControl=true;
    assert(y7read(y7layout(panel,270))==Y7_TAG);
    switchControl=false;
    enabled=false;
    assert(y7read(y7layout(panel,270))==Y7_TAG);
    enabled=true;
    primary=dp;
    outer={0,0,1920,1080};
    // AppKit y is measured upward from the main screen's lower edge.
    inner={-1520,-952,1520,952};
    saved="{{-1059,1437},{598,280}}";
    assert(y7read(y7layout(panel,90))==old);
    inner={1920,1080,1520,952};
    saved="{{2381,-595},{598,280}}";
    assert(y7read(y7layout(panel,90))==old);
    saved="{{461,357},{598,280}}";
    assert(y7read(y7layout(panel,90))==Y7_TAG);
    saved="{{1900,-100},{120,80}}";
    assert(y7read(y7layout(panel,90))==y7pack({0,20,100,100}));
    inner={-760,0,760,476};
    saved="{{-529.5,782.5},{299,140}}";
    assert(y7read(y7layout(panel,270))==old);
    for(int angle:{0,90,180,270}){
        double w=angle%180?1520:952,h=angle%180?952:1520;
        for(double scale:{.75,1.,1.5,2.}){
            inner={-w*scale,200,w*scale,h*scale};
            char buf[160];
            snprintf(buf,sizeof buf,"{{%.8f,%.8f},{%.8f,%.8f}}",
                     -.75*inner.w,880-.75*inner.h,.5*inner.w,.25*inner.h);
            saved=buf;
            auto f=y7read(y7layout(panel,angle));
            assert(f==y7pack({380,476,1140,714}));
            for(int m=0;m<8;m++){
                auto word=panelRequestForAngle(f,1,m,angle);
                unsigned base[]={0x5948,0x5950,0x5958,0x5940};
                assert((word>>48)==base[angle/90]+m && (word<<16)==(f<<16));
                if(angle==270)assert(word==panelRequest(f,1,m));
            }
            assert(panelRequestForAngle(f,0,1,angle)==Y7_TAG);
            assert(panelRequestForAngle(f,1,8,angle)==Y7_TAG);
            assert(panelRequestForAngle(Y7_TAG,1,0,angle)==Y7_TAG);
        }
    }
    assert(panelRequestForAngle(old,1,0,45)==Y7_TAG);
    inner={0,0,1520,952};
    primary=panel;
    for(auto f:{"{{0,0},{1520,952}}","{{-1,-1},{1522,954}}","{{nan,10},{80,40}}",
                "{{inf,0},{99,88}}","{{1,1},{1e309,42}}","{{0,1},{120,-3}}",
                "{{0,2},{50,60}}bad","{{2,3},{15,19}}","{{1520,55},{40,80}}"}) {
        saved=f;
        assert(y7read(y7layout(panel,270))==Y7_TAG);
    }
    saved=nullptr;
    assert(y7read(y7layout(panel,270))==Y7_TAG);
}

static void windowTests() {
    constexpr double nan=std::numeric_limits<double>::quiet_NaN();
    constexpr double inf=std::numeric_limits<double>::infinity();
    for(int single:{0,1}) {
        assert(y7windowAlpha(0,0,single)==single);
        assert(y7windowAlpha(1,1,single) && y7windowAlpha(1,.25,single));
        for(double bad:{nan,inf,-inf,-1.,-0.,0.,1.5})assert(!y7windowAlpha(1,bad,single));
    }
    const uint64_t frame=y7pack({380,476,1140,714});
    const uint64_t half=y7pack({0,0,760,952});
    for(int a:{0,90,180,270}) {
        double w=a%180?1520:952,h=a%180?952:1520;
        Y7Layout d={0,0,w,h,h,a,0};
        auto single=[&](Y7Layout layout,uint64_t f){
            return y7singlePanel(layout,f,1,1,0,1,1,a);
        };
        for(unsigned flags=0;flags<32;flags++)for(unsigned count:{0u,1u,2u,8u}) {
            int shown=flags&16?a:(a+90)%360;
            assert(y7singlePanel(d,frame,flags&1,flags&2,flags&4,flags&8,count,shown)
                   ==(a!=0 && flags==27 && count==1));
        }
        assert(single(d,frame)==(a!=0));
        assert(single(d,y7pack({0,0,759,952}))==(a!=0));
        assert(!single(d,half) && !single(d,Y7_TAG) && !single(d,Y7_VIEW_CLEAR));
        assert(!single(d,panelRequestForAngle(frame,1,0,a)));
        for(auto stale:{Y7Layout{-w,0,w,h,h,a,0},Y7Layout{0,1,w,h,h,a,0},
                        Y7Layout{0,0,w,h,h+1,a,0},Y7Layout{0,0,w,h,h,a,1}})
            assert(!single(stale,frame));
        // On-screen window metadata uses top-left Quartz points even in
        // portrait. A containing parent cannot expand the saved rectangle.
        const int allow=single(d,frame);
        auto window=[&](double x,double y,double width,double height){
            return y7visiblePanelOnScreen(d,frame,x,y,width,height,allow);
        };
        assert(window(0,0,w,h)==(a?frame:Y7_TAG));
        assert(window(w/4,h/2,w/2,h/4)==frame);
        assert(window(w/2,h/2,w/2,h/4)==y7pack({760,476,1140,714}));
        assert(window(w/2+8,h/2,w/2,h/4)==Y7_TAG);
        assert(window(w*3/4,h/2,w/4,h/4)==Y7_TAG);
        for(double bad:{nan,inf,-inf}) {
            assert(window(bad,0,w,h)==Y7_TAG && window(0,bad,w,h)==Y7_TAG);
            assert(window(0,0,bad,h)==Y7_TAG && window(0,0,w,bad)==Y7_TAG);
        }
        for(double bad:{-1.,0.,15.,65537.})
            assert(window(0,0,bad,h)==Y7_TAG && window(0,0,w,bad)==Y7_TAG);
        for(int mirror:{0,1}) {
            d.mirrored=mirror;
            const int automatic=(!a && !mirror)?8:0;
            assert(y7keyboardMode(d,0,0,1)==(mirror?0:a?1:8));
            for(long m:{std::numeric_limits<long>::min(),-1L,9L,std::numeric_limits<long>::max()})
                assert(y7pointerMode(d,1,m)==automatic);
            for(int m=0;m<=8;m++) {
                assert(y7pointerMode(d,0,m)==automatic);
                assert(y7pointerMode(d,1,m)==m);
                assert(y7keyboardMode(d,1,m,1)==m);
            }
        }
        d.angle=-1;
        assert(y7pointerMode(d,1,0)==8 && !single(d,frame));
    }
    puts("PASS keyboard window metadata, single-panel guards and 0/90/180/270 mode policy");
}

static void mirrorTests() {
    primary=dp;
    mirrorSource=dp;
    assert(!y7layoutValid(y7layout(panel,90))); // transient inconsistent topology
    mirrors=true;
    unsigned leader=77;
    switchDuringRead=true;
    assert(!y7layoutValid(y7layoutSource(panel,90,&leader)) && !leader);
    switchDuringRead=false;
    mirrorSource=dp;
    assert(y7layoutValid(y7layoutSource(panel,90,&leader)) && leader==dp);
    saved="{{480,270},{960,270}}";
    for(int a:{0,90,180,270}) {
        auto d=y7layout(panel,a);
        assert(d.mirrored && y7read(d)==y7pack({380,476,1140,714}));
        uint64_t word=y7viewport(d);
        assert((word>>48)==0x5960u+unsigned(a/90));
        Y7Rect v=y7unpack(word);
        assert(!v.left && v.right==(a%180?3040:1904));
        assert(v.top==(a%180?97:985) && v.bottom==(a%180?1807:2055));
        assert(y7viewport({0,0,a%180?1520.:952.,a%180?952.:1520.,1080,a,1})==Y7_VIEW_CLEAR);
        unsigned w=a%180?3040:1904,h=a%180?1904:3040;
        auto fit=[&](double width,double height){
            return y7viewport({0,0,width,height,1080,a,1});
        };
        for(unsigned inset:{1u,97u,200u}){
            auto horizontal=y7unpack(fit(w-2*inset,h));
            assert(horizontal.left==inset && horizontal.right==w-inset &&
                   horizontal.top==0 && horizontal.bottom==h);
            auto vertical=y7unpack(fit(w,h-2*inset));
            assert(vertical.top==inset && vertical.bottom==h-inset &&
                   vertical.left==0 && vertical.right==w);
        }
        auto narrow=y7unpack(fit(w/4,h)),shorter=y7unpack(fit(w,h/4));
        assert(narrow.right-narrow.left==w/4 && shorter.bottom-shorter.top==h/4);
        assert(fit(w/4-2,h)==Y7_VIEW_CLEAR && fit(w,h/4-2)==Y7_VIEW_CLEAR);
    }
    unsigned count=writes;
    auto d=y7layout(panel,270);
    y7sendview(d);
    assert(writes==++count && message==y7viewport(d));
    assert(y7sendbounds(panelRequestForAngle(y7read(d),1,0,d.angle)));
    assert(writes==++count && (message>>48)==0x5940);
    assert(!y7sendbounds(Y7_TAG) && message==Y7_TAG && writes==++count);
    enabled=false;
    assert(y7read(d)==Y7_TAG);
    y7sendview(d);
    assert(writes==++count && message==y7viewport(d));
    primary=panel;
    mirrorSource=0;
    inner={0,0,1280,1024};
    assert(y7layoutValid(y7layoutSource(panel,270,&leader)) && leader==panel);
    d=y7layout(panel,270);
    auto bars=y7unpack(y7viewport(d));
    assert(bars.left==330 && bars.right==2710 && !bars.top && bars.bottom==1904);
    mirrors=false;
    d=y7layout(panel,270);
    assert(y7viewport(d)==Y7_VIEW_CLEAR);
    fail=true;
    y7sendview(d);
    assert(writes==++count && message==Y7_VIEW_CLEAR);
    fail=false;
    y7sendview(d);
    assert(writes==++count && message==Y7_VIEW_CLEAR);
    y7sendview(d);
    assert(writes==count);
    assert(y7viewport({0,0,0,1080,1080,90,1})==Y7_VIEW_CLEAR);
    assert(y7viewport({0,0,1920,1080,1080,45,1})==Y7_VIEW_CLEAR);
    assert(y7viewport({0,0,std::numeric_limits<double>::quiet_NaN(),1080,1080,90,1})==Y7_VIEW_CLEAR);
}
static void calibrationTests() {
    for(int a:{0,90,180,270}) {
        const unsigned w=a%180?3040:1904,h=a%180?1904:3040;
        const unsigned bar=a%180?97:985;
        const Y7Layout d={0,0,1920,1080,1080,a,1};
        const Y7Layout exact={0,0,double(w),double(h),1080,a,1};
        for(int axes:{0,1,2}) {
            const uint64_t tag=(UINT64_C(0x5960)+axes*4+a/90)<<48;
            const uint64_t full=axes ? tag | (uint64_t(w)<<12) | h : Y7_VIEW_CLEAR;
            const uint64_t fit=tag | (uint64_t(bar)<<24) | (uint64_t(w)<<12) | (h-bar);
            assert(y7calibratedView(d,axes,0)==fit);
            assert(y7calibratedView(d,axes,1)==full);
            assert(y7calibratedView(exact,axes,0)==full);
            assert(y7calibratedView(exact,axes,1)==full);
            assert(y7calibratedView({0,0,1,1080,1080,a,1},axes,0)==Y7_VIEW_CLEAR);
            for(int crop:{0,1}) {
                for(auto bad:{Y7Layout{0,0,1920,1080,1080,a,0},
                              Y7Layout{0,0,1920,1080,1080,45,1},
                              Y7Layout{0,0,1920,0,1080,a,1},
                              Y7Layout{0,0,1920,1080,std::numeric_limits<double>::infinity(),a,1}})
                    assert(y7calibratedView(bad,axes,crop)==Y7_VIEW_CLEAR);
            }
        }
        for(int bad:{-1,3,std::numeric_limits<int>::max(),std::numeric_limits<int>::min()})
            assert(y7calibratedView(d,bad,1)==y7viewport(d));
        for(int bad:{-1,2,std::numeric_limits<int>::max()})
            assert(y7calibratedView(d,2,bad)==y7viewport(d));
    }
    // Exercise both senders against the same clear cache, including retry
    // and the periodic lease refresh required for non-empty viewports.
    Y7Layout d={0,0,1920,1080,1080,270,1};
    unsigned count=writes;
    y7sendcalibrated(d,2,1);
    assert(writes==++count && message==y7calibratedView(d,2,1));
    y7sendcalibrated(d,2,1);
    assert(writes==++count && message==y7calibratedView(d,2,1));
    y7sendview(d);
    assert(writes==++count && message==y7viewport(d));
    y7sendcalibrated(d,1,0);
    assert(writes==++count && message==y7calibratedView(d,1,0));
    d.mirrored=0;
    fail=true;
    y7sendcalibrated(d,1,0);
    assert(writes==++count && message==Y7_VIEW_CLEAR);
    fail=false;
    y7sendview(d);
    assert(writes==++count && message==Y7_VIEW_CLEAR);
    y7sendcalibrated(d,2,1);
    assert(writes==count);
}
int main(){
    frameTests();
    windowTests();
    mirrorTests();
    calibrationTests();
    puts("PASS built-in keyboard and mirror geometry: four rotations, main/extended, clipping, scale, invalid layout, independent release and retry");
}
