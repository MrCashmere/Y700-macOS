// SPDX-License-Identifier: BSD-2-Clause-Patent
// Exercise the same freestanding entry points against in-memory devices.
#include "driver.cpp"
#include "../y700-macos/drivers/board/erhai/touch/TouchNative.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#if defined(Y700_BUILTIN)
#include "PanelState.h"
#include "DisplayGeometry.h"
#include <initializer_list>
#endif
static uint8_t instance[0x240], data[256];
static Finger direct[10];
static erhaitouch::NativeRouter native;
static unsigned rawCount,reports,originalCalls,cancels,liveBuffers;
static int fail;
static unsigned long length;
static uint64_t tick=100;
static bool down;
static int endpoint;
extern "C" uint64_t mach_absolute_time() {return tick;}
extern "C" void absolutetime_to_nanoseconds(uint64_t v,uint64_t *o) {*o=v;}
extern "C" void IOLog(const char *,...) {}
extern "C" bool markInternal(void *device,const char *name,bool value) {
    assert(device==&endpoint && !strcmp(name,"Built-In") && value);
    return true;
}
extern "C" void contacts(void *s,const Finger *p,unsigned n) {
    assert(s==instance && n<=10);
    erhaitouch::NativeContact points[10]{};
    for(unsigned j=0;j<n;j++){
        assert(p[j].id>0 && p[j].id<=10);
        direct[j]=p[j];
        points[j]={p[j].id,p[j].palm!=0,p[j].x,p[j].y};
    }
    erhaitouch::NativeOut out{};
    erhaitouch::nativeUpdate(native,points,n,Y7_PANEL_W,Y7_PANEL_H,out);
    rawCount=n;
}
extern "C" int rotation(void *,uint64_t v){
    originalCalls++;return v==270?0:-1;
}
extern "C" void deliver(void *,const void *) {cancels++;}
extern "C" void *copyBuffer(const void *in,unsigned long n,unsigned dir,bool contiguous){
    assert(!dir && !contiguous && n<=sizeof(data) && !liveBuffers);
    if(fail){--fail;return nullptr;}
    liveBuffers++;
    length=n;memcpy(data,in,n);return data;
}
extern "C" int handle(void *device,void *b,unsigned type,unsigned options){
    assert(device==&endpoint && b==data && !type && !options && liveBuffers==1);
    if(length==10) {
        assert(data[0]==1 && (data[1]==0||data[1]==16||data[1]==17));
        assert(data[2]+256*data[3]<=33919 && data[4]+256*data[5]<=23999);
    }else assert(length==6 && data[0]==2 && (data[1]==0||data[1]==2||data[1]==3) && data[3]<128 && data[5]<128);
    down=data[1]&1;reports++;return 0;
}
extern "C" void release(void *p){assert(p==data && liveBuffers==1);liveBuffers--;}
#if defined(Y700_BUILTIN)
#include "TestTouchMap.h"
#endif
int main(){
    uint8_t pen[115];
    for(unsigned i=0;i<sizeof pen;i++)pen[i]=uint8_t(i);
    auto *buf=y7_descriptor(pen,115,0,&endpoint);
    assert(length==115+sizeof(y7::mouse) && !memcmp(buf,pen,115));
    assert(!memcmp(data+115,y7::mouse,sizeof(y7::mouse)));
    release(buf);
    void *endpointPtr=&endpoint;
    memcpy(instance+0x1e8,&endpointPtr,sizeof endpointPtr);
    assert(!y7_configure(instance,270) && y7_configure(instance,42)==-1 && originalCalls==2);
    assert(y7_configure(instance,Y7_TAG|1)!=0);
    Finger f[]={{1,0,951,1519},{2,0,1850,10}};
    auto frame=[&](unsigned n){y7_contacts(instance,f,n);assert(!liveBuffers);};
    const auto r=y7pack({461,315,1059,595});
    assert(!y7_configure(instance,r));
    assert(y7_configure(instance,y7pack({1,1,Y7_W-1,Y7_H-1}))!=0 && !geometry);
    assert(y7_configure(instance,y7pack({0,0,Y7_W,Y7_H}))!=0 && !geometry);
    frame(2);assert(rawCount==2 && !reports);
    assert(routeCounts.direct==2 && !routeCounts.keys && !routeCounts.ignored);
    frame(2);assert(routeCounts.direct==2);
    assert(!y7_configure(instance,r));
    frame(2);assert(rawCount==2 && !reports); // no change mid-contact
    frame(0);
    frame(2);assert(rawCount==1 && reports==2 && down);
    assert(data[2]+256*data[3]==1519*32767/3039);
    assert(data[4]+256*data[5]==32767-951*32767/1903);
    fail=1;frame(0);assert(!down && reports==3);
    frame(2);assert(down);
    y7_cancel(instance,nullptr);assert(!down && cancels==1);
    frame(2);assert(down);
    tick+=Y7_TTL_NS;
    frame(2);assert(!down && rawCount==1);
    frame(0);frame(2);assert(!down && rawCount==2);
    frame(0);
    assert(!y7_configure(instance,r));
    instance[0x20f]=16;frame(2);assert(rawCount==2 && !down);
    frame(0);instance[0x20f]=0;
    frame(2);assert(down);
    assert(!y7_configure(instance,Y7_TAG));
    frame(0);assert(!down);
    frame(2);assert(rawCount==2 && !down);
    assert(originalCalls==2 && !liveBuffers);
    frame(0);
    assert(!y7_configure(instance,(r-Y7_TAG)|Y7_PEN_TAG));
    frame(1);assert(length==10 && down);
    assert(!y7_configure(instance,Y7_TAG));
    frame(0);assert(length==10 && !down);
#if defined(Y700_BUILTIN)
    testTouchMap();
#endif
    puts("PASS driver integration model: original APIs, descriptor, absolute pointer, real pen, expiry and cancellation");
}
