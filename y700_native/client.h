// SPDX-License-Identifier: MIT
// Optional build of the existing LockKeyboard launch agent. No event APIs.
#pragma once
#ifdef Y700_CROSS
typedef struct {double x,y,w,h;} Y7Bounds;
extern Y7Bounds CGDisplayBounds(unsigned);
extern int CGGetActiveDisplayList(unsigned,unsigned*,unsigned*);
extern unsigned CGMainDisplayID(void),CGDisplayMirrorsDisplay(unsigned);
extern unsigned CGDisplayIsBuiltin(unsigned),CGDisplayIsAsleep(unsigned);
extern unsigned CGDisplayIsActive(unsigned),CGDisplayIsInMirrorSet(unsigned);
extern int usleep(unsigned), sscanf(const char*,const char*,...);
extern unsigned long CFGetTypeID(CFTypeRef),CFStringGetTypeID(void);
extern unsigned char CFStringGetCString(CFTypeRef,char*,long,unsigned);
extern CFTypeRef CFNumberCreate(void*,int,const void*);
extern unsigned char CFPreferencesGetAppBooleanValue(CFTypeRef,CFTypeRef,unsigned char*);
extern unsigned char CFPreferencesAppSynchronize(CFTypeRef);
extern CFTypeRef CFPreferencesCopyAppValue(CFTypeRef,CFTypeRef);
extern void *IOServiceMatching(const char*);
extern unsigned IOServiceGetMatchingService(unsigned,void*),IOObjectRelease(unsigned);
extern int IORegistryEntrySetCFProperty(unsigned,CFTypeRef,CFTypeRef);
#else
#include <IOKit/IOKitLib.h>
#endif
#include "DisplayGeometry.h"
static inline Y7Layout y7layoutSource(unsigned d,int angle,unsigned *leader) {
    Y7Layout none={0,0,0,0,0,-1,0};
    if(leader)*leader=0;
    if(!d || angle<0 || !CGDisplayIsBuiltin(d) || CGDisplayIsAsleep(d))return none;
    unsigned main=CGMainDisplayID();
    int mirror=!!CGDisplayIsInMirrorSet(d);
    unsigned source=CGDisplayMirrorsDisplay(d);
    if(!main || source==d || (source && !mirror))return none;
    if(!source)source=d;
    if(!CGDisplayIsActive(source))return none;
#ifdef Y700_CROSS
    Y7Bounds r=CGDisplayBounds(source);
    Y7Layout layout={r.x,r.y,r.w,r.h,CGDisplayBounds(main).h,angle,mirror};
#else
    CGRect r=CGDisplayBounds(source);
    Y7Layout layout={r.origin.x,r.origin.y,r.size.width,r.size.height,
                     CGDisplayBounds(main).size.height,angle,mirror};
#endif
    // Do not combine bounds from one source with the axis policy of another
    // while Quartz is changing the mirror group.
    if(!y7layoutValid(layout) || main!=CGMainDisplayID() ||
       mirror!=!!CGDisplayIsInMirrorSet(d) ||
       CGDisplayMirrorsDisplay(d)!=(source==d?0:source) || !CGDisplayIsActive(source))return none;
    if(leader)*leader=source;
    return layout;
}
static inline Y7Layout y7layout(unsigned d,int angle) {
    return y7layoutSource(d,angle,0);
}
static uint64_t y7read(Y7Layout layout) {
    // R3.3 keyboard ABI. Never treat the sole active display of a mirror
    // pair as the keyboard panel, even when its logical size matches.
    unsigned n=0;
    if(!y7layoutValid(layout) || layout.angle!=270 || layout.mirrored ||
       layout.left || layout.top || layout.width!=Y7_W || layout.height!=Y7_H ||
       CGGetActiveDisplayList(0,0,&n) || n!=1)return Y7_TAG;
    const CFTypeRef ua=CFSTR("com.apple.universalaccess");
    unsigned char valid=0;
    if(!CFPreferencesAppSynchronize(ua) ||
       !CFPreferencesGetAppBooleanValue(CFSTR("virtualKeyboardOnOff"),ua,&valid) || !valid ||
        CFPreferencesGetAppBooleanValue(CFSTR("switchOnOffKey"),ua,0))return Y7_TAG;
    const CFTypeRef domain=CFSTR("com.apple.AssistiveControl.virtualKeyboard");
    if(!CFPreferencesAppSynchronize(domain))return Y7_TAG;
    CFTypeRef value=CFPreferencesCopyAppValue(CFSTR("PanelFrame"),domain);
    if(!value)return Y7_TAG;
    char buf[160];
    uint64_t result=Y7_TAG;
    if(CFGetTypeID(value)==CFStringGetTypeID() && CFStringGetCString(value,buf,sizeof(buf),0x08000100))
        result=y7frame(buf);
    CFRelease(value);
    return result;
}
static int y7write(uint64_t bounds) {
    unsigned device=IOServiceGetMatchingService(0,IOServiceMatching("ErhaiTouchHID"));
    if(!device)return 0;
    CFTypeRef number=CFNumberCreate(0,4,&bounds); // kCFNumberSInt64Type
    int ok=0;
    if(number) {
        ok=IORegistryEntrySetCFProperty(device,CFSTR("erhai-touch-rotation"),number)==0;
        CFRelease(number);
    }
    IOObjectRelease(device);
    return ok;
}
static int y7sendbounds(uint64_t bounds) {
    static int sent;
    if(bounds==Y7_TAG && !sent)return 0;
    if(!y7write(bounds))return 0;
    sent=bounds!=Y7_TAG;
    return sent;
}
static inline void y7sendcalibrated(Y7Layout layout,int axes,int crop) {
    // The viewport has its own lease, even with no keyboard running.
    static int cleared;
    uint64_t view=y7calibratedView(layout,axes,crop);
    if(view==Y7_VIEW_CLEAR && cleared)return;
    cleared=y7write(view) && view==Y7_VIEW_CLEAR;
}
static inline void y7sendview(Y7Layout layout) {
    y7sendcalibrated(layout,0,0);
}
