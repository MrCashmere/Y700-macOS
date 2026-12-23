// SPDX-License-Identifier: MIT
// Optional build of the existing LockKeyboard launch agent. No event APIs.
#pragma once
#ifdef Y700_CROSS
typedef struct {double x,y,w,h;} Y7Bounds;
extern Y7Bounds CGDisplayBounds(unsigned);
extern int CGGetActiveDisplayList(unsigned,unsigned*,unsigned*);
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
#include "frame.h"
static uint64_t y7read(unsigned d) {
    unsigned n=0;
    if(!d || CGGetActiveDisplayList(0,0,&n) || n!=1)return Y7_TAG;
#ifdef Y700_CROSS
    Y7Bounds r=CGDisplayBounds(d);
    if(r.x || r.y || r.w!=Y7_W || r.h!=Y7_H)return Y7_TAG;
#else
    CGRect r=CGDisplayBounds(d);
    if(r.origin.x || r.origin.y || r.size.width!=Y7_W || r.size.height!=Y7_H)return Y7_TAG;
#endif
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
static int y7sendbounds(uint64_t bounds) {
    static int sent;
    if(bounds==Y7_TAG && !sent)return 0;
    unsigned device=IOServiceGetMatchingService(0,IOServiceMatching("ErhaiTouchHID"));
    if(!device)return 0;
    CFTypeRef number=CFNumberCreate(0,4,&bounds); // kCFNumberSInt64Type
    if(number) {
        if(IORegistryEntrySetCFProperty(device,CFSTR("erhai-touch-rotation"),number)==0)
            sent=bounds!=Y7_TAG;
        CFRelease(number);
    }
    IOObjectRelease(device);
    return sent;
}
#ifndef Y700_BRIDGE
static int y7publish(unsigned d,int active) {
    return y7sendbounds(active?y7read(d):Y7_TAG);
}
#endif
