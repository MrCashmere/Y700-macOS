// SPDX-License-Identifier: BSD-2-Clause-Patent
// Board extension for the pinned TB322FU Nt36536.o only. All report
// routing happens on the existing serialized SPI worker.
#include "Pointer.h"
#if defined(Y700_BUILTIN)
#include "NativeOutput.h"
#endif
using namespace y7;
extern "C" void contacts(void *,const Finger *,unsigned)
    __asm__("__ZN13ErhaiTouchHID15processContactsEPKN10erhaitouch11InjectPointEj");
extern "C" void deliver(void *,const void *)
    __asm__("__ZN13ErhaiTouchHID13deliverNativeERKN10erhaitouch9NativeOutE");
extern "C" int rotation(void *,uint64_t) __asm__("__ZN13ErhaiTouchHID15requestRotationEy");
extern "C" void *copyBuffer(const void *,unsigned long,unsigned,bool)
    __asm__("__ZN24IOBufferMemoryDescriptor9withBytesEPKvmjb");
extern "C" int handle(void *,void *,unsigned,unsigned)
    __asm__("__ZN11IOHIDDevice12handleReportEP18IOMemoryDescriptor15IOHIDReportTypej");
extern "C" void release(void *) __asm__("__ZNK8OSObject7releaseEv");
extern "C" uint64_t mach_absolute_time(void);
extern "C" void absolutetime_to_nanoseconds(uint64_t,uint64_t *);
extern "C" void IOLog(const char *,...);
extern "C" bool markInternal(void *,const char *,bool)
    __asm__("__ZN15IORegistryEntry11setPropertyEPKcb");
static uint64_t geometry, updated;
static uint64_t viewport, viewUpdated;
static Router router;
static Pointer pointer;
static uint64_t now() {
    uint64_t ns=0;
    absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
    return ns;
}
static void keyboardGeometry(uint64_t next) {
    const uint64_t prior=__atomic_exchange_n(&geometry,next,__ATOMIC_ACQ_REL);
    __atomic_store_n(&updated,now(),__ATOMIC_RELEASE);
    if(bool(prior)!=bool(next))IOLog("Y700Native: keyboard-route=%u\n",unsigned(next!=0));
}
// Only reached after the stock OSNumber, single-key and caller checks.
// Existing degree values retain their original meaning. The tagged value
// represents only a rectangle, never an event or a pointer to memory.
extern "C" int y7_configure(void *self,uint64_t value) {
    if(viewTag(value)) {
        if(!validView(value))return int(0xe00002c2);
        const uint64_t next=value==Y7_VIEW_CLEAR?0:value;
        const uint64_t prior=__atomic_exchange_n(&viewport,next,__ATOMIC_ACQ_REL);
        __atomic_store_n(&viewUpdated,now(),__ATOMIC_RELEASE);
        // A later clear or lease expiry must not revive pre-mirror keys.
        if(next || prior)keyboardGeometry(0);
        if(prior!=next) {
            const auto area=y7unpack(next);
            IOLog("Y700Native: mirror=%u rotation=%u inset=%u/%u axes=%u\n",
                  unsigned(next!=0),unsigned((next>>48)&3)*90,area.left,area.top,directMode(next));
        }
        return 0;
    }
    if((value>>48)!=(Y7_TAG>>48) && (value>>48)!=(Y7_PEN_TAG>>48)
#if defined(Y700_BUILTIN)
        && !integrated(value)
#endif
       )return rotation(self,value);
    // R3.3 used 0x5940..47 for the 270-degree panel, in addition to
    // Y7_TAG and Y7_PEN_TAG. Retire later orientation tags locally.
    const bool bad=value!=Y7_TAG && ((value>>48)>0x5947 || !y7valid(y7unpack(value)));
    const uint64_t stamp=__atomic_load_n(&viewUpdated,__ATOMIC_ACQUIRE);
    const bool mirror=__atomic_load_n(&viewport,__ATOMIC_ACQUIRE) && fresh(now(),stamp);
    keyboardGeometry(bad || mirror || value==Y7_TAG ? 0 : value);
    return bad?int(0xe00002c2):0;
}
extern "C" void *y7_descriptor(const uint8_t *pen,unsigned long length,unsigned direction,void *spiPen) {
    constexpr unsigned original=115;
    if(length!=original)return copyBuffer(pen,length,direction,false);
    // NT36536's pen and finger endpoints are both soldered to the same SPI bus.
    if(spiPen)markInternal(spiPen,"Built-In",true);
    uint8_t desc[original+sizeof(mouse)];
    __builtin_memcpy(desc,pen,original);
    __builtin_memcpy(desc+original,mouse,sizeof(mouse));
    IOLog("Y700Native: auxiliary digitizer puck, id 2; R3.3 keyboard and mirror viewport\n");
    return copyBuffer(desc,sizeof(desc),direction,false);
}
static inline void *device(void *self) {
    void *p;
    __builtin_memcpy(&p,static_cast<uint8_t *>(self)+0x1e8,sizeof(p));
    return p;
}
struct Output {
    void *pen;
    bool penFormat;
    bool operator()(const uint8_t *bytes,unsigned len) const {
        if(!pen)return false;
        // Optional comparison mode: only if explicitly requested by the
        // panel owner, use the original 10-byte SPI tablet report instead.
        uint8_t tablet[10]={};
        bool button=bytes[1]==3;
        if(penFormat){
            unsigned x=(bytes[2]+256u*bytes[3])*33919u/32767u;
            unsigned y=(bytes[4]+256u*bytes[5])*23999u/32767u;
            tablet[0]=1;tablet[1]=button?0x11:bytes[1]?0x10:0;
            tablet[2]=uint8_t(x);tablet[3]=uint8_t(x>>8);
            tablet[4]=uint8_t(y);tablet[5]=uint8_t(y>>8);
            tablet[7]=button?0x20:0;
            bytes=tablet;len=sizeof(tablet);
        }
        void *buf=copyBuffer(bytes,len,0,false);
        if(!buf)return false;
        int result=handle(pen,buf,0,0);
        release(buf);
        static bool verified,failed;
        if(result && !failed){failed=true; IOLog("Y700Native: report error %#x\n",result);}
        if(!result && !verified && button){
            verified=true; IOLog("Y700Native: first pointer down submitted\n");
        }
        return !result;
    }
};
static bool penFormat;
// Called only by the serialized SPI worker. Keep aggregate route counts,
// never coordinates, contact IDs, keycodes or HID payloads. Bound the log
// rate even on a noisy panel. A report is not proof of desktop delivery.
struct RouteCounts {
    unsigned direct,keys,ignored;
    uint64_t last;
    void sample(unsigned *out) const {
        out[0]=__atomic_load_n(&direct,__ATOMIC_RELAXED);
        out[1]=__atomic_load_n(&keys,__ATOMIC_RELAXED);
        out[2]=__atomic_load_n(&ignored,__ATOMIC_RELAXED);
    }
    void observe(unsigned previous,const Router &r,const Batch &b,uint64_t time) {
        unsigned freshIDs=r.seen & ~previous;
        if(!freshIDs)return;
        unsigned next=0;
        for(unsigned i=0;i<b.size;i++)next|=1u<<b.direct[i].id;
        for(unsigned bit=2;bit<=1024;bit<<=1){
            if(!(freshIDs&bit))continue;
            unsigned *count=(next&bit)?&direct:(r.converted&bit)?&keys:&ignored;
            __atomic_fetch_add(count,1u,__ATOMIC_RELAXED);
        }
        if(last && time-last<UINT64_C(10000000000))return;
        last=time;
        unsigned counts[3];
        sample(counts);
        IOLog("Y700Native: starts direct=%u keyboard=%u filtered=%u\n",counts[0],counts[1],counts[2]);
    }
};
static RouteCounts routeCounts;
#if defined(Y700_BUILTIN)
// Read only independent atomic values. The menu must never follow a live
// SPI device pointer or read the worker's current fingers and pen state.
extern "C" void y700_touch_sample(unsigned *out) {
    routeCounts.sample(out);
    const uint64_t stamp=__atomic_load_n(&updated,__ATOMIC_ACQUIRE);
    const uint64_t value=__atomic_load_n(&geometry,__ATOMIC_ACQUIRE);
    const uint64_t viewStamp=__atomic_load_n(&viewUpdated,__ATOMIC_ACQUIRE);
    const uint64_t view=__atomic_load_n(&viewport,__ATOMIC_ACQUIRE);
    const uint64_t time=now();
    const bool active=view && fresh(time,viewStamp);
    const unsigned turns=unsigned(view>>48)&3u;
    out[3]=value && fresh(time,stamp) && !active;
    out[4]=active;
    out[5]=turns*90;
    out[6]=directMode(view);
}
#endif
extern "C" void y7_contacts(void *self,const Finger *f,unsigned n) {
    uint64_t ts=__atomic_load_n(&updated,__ATOMIC_ACQUIRE);
    uint64_t value=__atomic_load_n(&geometry,__ATOMIC_ACQUIRE);
    uint64_t vts=__atomic_load_n(&viewUpdated,__ATOMIC_ACQUIRE);
    uint64_t view=__atomic_load_n(&viewport,__ATOMIC_ACQUIRE);
    const uint64_t time=now();
    if(!fresh(time,vts))view=0;
    auto *bytes=static_cast<uint8_t *>(self);
    void *pen=device(self);
    Y7Rect rect{};
    // Real pen in range takes precedence. No panel or stale announcement
    // means no new conversions. Existing gestures keep their initial route.
    if(!view && pen && !bytes[0x20f] && value && fresh(time,ts))rect=y7unpack(value);
    if(!rect.right && !router.seen && !pointer.pressed && !n) {
        contacts(self,f,n);
        return;
    }
    const unsigned previous=router.seen;
    Batch b=router.route(f,n,rect,view);
    routeCounts.observe(previous,router,b,time);
    if(b.cancelDirect) {
        // Nt36536's palm path sends Untouch before lift. Omitting active
        // IDs would instead commit a tap when the viewport changes.
        Finger cancel[10]{};
        unsigned count=0;
        for(uint8_t id=1;id<=10;id++)
            if(b.cancelDirect&(1u<<id))cancel[count++]={id,1,0,0};
        contacts(self,cancel,count);
        if(b.size)contacts(self,cancel,0); // end palm suppression before new IDs
    }
    contacts(self,b.direct,b.size);
#if defined(Y700_BUILTIN)
    if(b.start) {
        // Old ID up and new ID down can occur in the same SPI report.
        // Complete release with the old format and transform first.
        pointer.release(NativeOutput{Output{pen,penFormat},currentMode,currentTurns});
        if(pointer.pressed) {
            router.owner=0;
            return;
        }
        currentMode=integrated(value)?unsigned((value>>48)&7):legacy;
        currentTurns=3; // R3.3 panelRequest always uses the 270-degree orientation
        penFormat=(value>>48)==(Y7_PEN_TAG>>48) || (currentMode!=legacy && currentMode>=4);
    }
    pointer.apply(b,NativeOutput{Output{pen,penFormat},currentMode,currentTurns});
#else
    if(b.start && !pointer.pressed)penFormat=(value>>48)==(Y7_PEN_TAG>>48);
    pointer.apply(b,Output{pen,penFormat});
#endif
}
extern "C" void y7_cancel(void *self,const void *original) {
#if defined(Y700_BUILTIN)
    pointer.release(NativeOutput{Output{device(self),penFormat},currentMode,currentTurns});
#else
    pointer.release(Output{device(self),penFormat});
#endif
    router={};
    deliver(self,original);
}
