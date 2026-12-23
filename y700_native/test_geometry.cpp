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
static unsigned primary=panel,mirrorSource,activeCount=1;
static bool listError;
int CGGetActiveDisplayList(unsigned count,unsigned *ids,unsigned *n) {
    assert(!count && !ids && n);
    *n=activeCount;
    return listError;
}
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
    for(int a:{0,90,180})assert(y7read(y7layout(panel,a))==Y7_TAG);
    for(unsigned count:{0u,2u,3u}){
        activeCount=count;
        assert(y7read(y7layout(panel,270))==Y7_TAG);
    }
    activeCount=1;
    listError=true;
    assert(y7read(y7layout(panel,270))==Y7_TAG);
    listError=false;
    for(auto bounds:{Y7Bounds{1,0,1520,952}, Y7Bounds{0,-1,1520,952},
                     Y7Bounds{0,0,760,476}, Y7Bounds{0,0,1920,1080}}){
        inner=bounds;
        assert(y7read(y7layout(panel,270))==Y7_TAG);
    }
    inner={0,0,1520,952};
    for(auto f:{"{{-1,-1},{1522,954}}","{{nan,10},{80,40}}",
                "{{inf,0},{99,88}}","{{1,1},{1e309,42}}","{{0,1},{120,-3}}",
                "{{0,2},{50,60}}bad","{{2,3},{15,19}}","{{1520,55},{40,80}}"}) {
        saved=f;
        assert(y7read(y7layout(panel,270))==Y7_TAG);
    }
    saved="{{461,357},{598,280}}";
    for(int m=0;m<8;m++) {
        auto word=panelRequest(y7read(y7layout(panel,270)),1,m);
        assert((word>>48)==0x5940u+m && (word<<16)==(old<<16));
    }
    // A newly connected mirror must revoke the old keyboard lease even
    // when it reports the exact same desktop size and one active display.
    assert(y7sendbounds(panelRequest(old,1,0)));
    mirrors=true;
    assert(y7read(y7layout(panel,270))==Y7_TAG);
    assert(!y7sendbounds(y7read(y7layout(panel,270))) && message==Y7_TAG);
    mirrors=false;
    outer={0,0,1920,1080};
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
        assert(d.mirrored && y7read(d)==Y7_TAG);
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
    assert(!y7sendbounds(y7read(d)) && writes==count && message==y7viewport(d));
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
    mirrorTests();
    calibrationTests();
    puts("PASS R3.3 single-panel keyboard and independent four-way mirror calibration, release and retry");
}
