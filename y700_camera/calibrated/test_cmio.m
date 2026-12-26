// SPDX-License-Identifier: BSD-2-Clause-Patent
// Replay the staged extension's actual capture loop and start/stop methods.
// Ring, buffer pool, scheduling and IOKit are in process. Never open a device.
#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#import <CoreMediaIO/CoreMediaIO.h>
#import <CoreVideo/CoreVideo.h>
#import <CoreGraphics/CoreGraphics.h>
#import <mach/mach_time.h>
#include <assert.h>
#include <stdatomic.h>
#include "ErhaiCameraIsp.h"
#include "Sm8750CameraABI.h"

enum { width=64, height=48, kErhaiFps=30, kErhaiPoolBuffers=24, kErhaiFormat720p420v=0 };
typedef struct { unsigned width,height; int is420v; } ErhaiFormatSpec;
static const ErhaiFormatSpec kFormats[]={{width,height,1}};
static uint8_t raw[width*height*5/4], yuv[width*height*3/2];
static _Atomic(uint32_t) activeSensor;
static dispatch_block_t queued;
static dispatch_block_t duringProbe, afterLease;
static struct {
    uint32_t sensor;
    unsigned opens, closes, stops, sessions, waits, leases, releases, sent, deliveries;
    unsigned probes, lookups, dropped, rendered, matched, freed;
    int panel, held, locked, updated, failedAt15, noService, noMatch;
    uint64_t stamp;
} wire;
static id reported;

static CFMutableDictionaryRef matchingStub(const char *name) {
    assert(!wire.held && !wire.locked);
    wire.panel=!strcmp(name,"ErhaiTouchHID");
    assert(wire.panel || !strcmp(name,"Sm8750Camera"));
    if (wire.panel) ++wire.lookups;
    if (wire.noMatch) return NULL;
    return CFDictionaryCreateMutable(NULL,0,NULL,NULL);
}
static io_service_t provider(CFMutableDictionaryRef m) {
    assert(m);
    CFRelease(m);
    if (wire.panel && wire.noService) return 0;
    ++wire.matched;
    return wire.panel ? 8 : 7;
}
static void releaseService(io_service_t s) {
    assert(s==7 || s==8);
    ++wire.freed;
}
static CFTypeRef property(io_service_t s,CFStringRef key) {
    assert(s==8 && CFEqual(key,CFSTR("erhai-touch-rotation")));
    assert(!wire.held && !wire.locked);
    if (wire.sessions) {
        assert(wire.sent%15==0 && wire.probes==wire.sent/15);
        ++wire.probes;
        reported=wire.sent==15 ? @270 : @90;
    }
    if (duringProbe) duringProbe();
    return CFBridgingRetain(reported);
}
static kern_return_t openCamera(io_service_t s, io_connect_t *conn) {
    assert(s==7);
    ++wire.opens;
    *conn=13;
    return KERN_SUCCESS;
}
static kern_return_t method(io_connect_t conn,unsigned op,const void *in,size_t length,void *out,size_t *n) {
    assert(conn==13 && !wire.locked);
    if (op==kSm8750CameraLiveStart) {
        assert(!wire.held && length==sizeof(Sm8750CameraLiveStartArgs));
        assert(((const Sm8750CameraLiveStartArgs *)in)->sensor==wire.sensor);
        assert(++wire.sessions<=2);
        wire.probes=wire.sent=wire.waits=wire.rendered=wire.failedAt15=0;
        return KERN_SUCCESS;
    }
    if (op==kSm8750CameraLiveStop) {
        assert(!wire.held && *n==sizeof(Sm8750CameraLiveStatus));
        Sm8750CameraLiveStatus *st=out;
        st->version=kSm8750CameraLiveVersion;
        st->state=kSm8750CameraStopped;
        st->sensor=wire.sensor;
        st->cleanOff=1;
        ++wire.stops;
        return KERN_SUCCESS;
    }
    if (op==kSm8750CameraLiveRelease) {
        const Sm8750CameraLiveReleaseArgs *rel=in;
        assert(wire.held && length==sizeof *rel && rel->sequence==wire.leases && rel->slot==0);
        ++wire.releases;
        wire.held=0;
        return KERN_SUCCESS;
    }
    assert(op==kSm8750CameraLiveWait && !wire.held && *n==sizeof(Sm8750CameraLiveFrame));
    assert(++wire.waits<80);
    if (wire.sent==31) return wire.sessions==1 ? kIOReturnAborted : kIOReturnError;
    if (wire.waits==1) return kIOReturnTimeout;
    if (wire.sent==15 && !wire.failedAt15++) return kIOReturnTimeout;
    wire.held=1;
    Sm8750CameraLiveFrame *f=out;
    f->version=kSm8750CameraLiveVersion;
    f->sensor=wire.sensor;
    f->width=wire.waits==2 ? 0 : width;
    f->height=height; f->bytes=sizeof raw; f->stride=width*5/4;
    f->sequence=++wire.leases; f->sofTicks=10; f->gain=16384;
    f->bayer=wire.sensor==kSm8750CameraRear ? kSm8750CameraGRBG : kSm8750CameraRGGB;
    f->black=64;
    if (afterLease) afterLease();
    return KERN_SUCCESS;
}
static CVReturn allocate(CFDictionaryRef aux,CVPixelBufferRef *pb) {
    assert(aux && wire.held);
    if (wire.waits==3 || (wire.sent==15 && wire.failedAt15==2)) return kCVReturnError;
    *pb=(CVPixelBufferRef)yuv;
    return kCVReturnSuccess;
}
static CVReturn lockPixels(CVPixelBufferRef pb) {
    assert(!wire.locked && pb==(CVPixelBufferRef)yuv);
    if (wire.waits==4) return kCVReturnError;
    wire.locked=1;
    return kCVReturnSuccess;
}
static OSStatus sample(CMSampleBufferRef *output) {
    assert(!wire.locked && wire.held);
    if (wire.waits==5) return -1;
    *output=(CMSampleBufferRef)CFRetain(kCFBooleanTrue);
    return noErr;
}
static void observe(int flip,ErhaiIspDenoiseBuf *history) {
    const int want=wire.sent<15 || wire.sent>=30;
    assert(wire.locked && wire.held && flip==want);
    if (!wire.rendered || wire.updated!=flip)
        assert(!history->prevValid && !history->prevW && !history->prevH);
    else
        assert(history->prevValid);
    wire.updated=flip;
    ++wire.rendered;
}
static void note(int ignored,const char *format,...) {(void)ignored;(void)format;}
#define gLog 0
#undef os_log
#undef os_log_error
#undef os_log_debug
#define os_log note
#define os_log_error note
#define os_log_debug note
#define IOServiceMatching(name) matchingStub(name)
#define IOServiceGetMatchingService(port,m) provider(m)
#define IOObjectRelease(s) releaseService(s)
#define IORegistryEntryCreateCFProperty(s,key,a,f) property(s,key)
#define IOServiceOpen(s,task,type,conn) openCamera(s,conn)
#define IOServiceClose(c) ((void)(c),(void)++wire.closes)
#define IOConnectSetCFProperty(c,key,value) (CFEqual(key,CFSTR("Y700LiveCalibration")) ? kIOReturnUnsupported : 0)
#define IOConnectMapMemory64(c,m,t,a,s,f) (*(a)=(uintptr_t)raw,*(s)=sizeof raw,KERN_SUCCESS)
#define IOConnectUnmapMemory64(c,m,t,a) ((void)0)
#define IOConnectCallStructMethod method
#define erhaiPreferredAntiBandingHz() 50u
#define erhaiAttachColorSpace(p,y) ((void)0)
#define erhaiTicksToNs(x) (x)
#define CVPixelBufferPoolCreatePixelBufferWithAuxAttributes(a,p,d,o) allocate(d,o)
#define CVPixelBufferLockBaseAddress(p,f) lockPixels(p)
#define CVPixelBufferGetBaseAddressOfPlane(p,i) (yuv+(i)*width*height)
#define CVPixelBufferGetBaseAddress(p) yuv
#define CVPixelBufferGetBytesPerRowOfPlane(p,i) width
#define CVPixelBufferGetBytesPerRow(p) (4*width)
#define CVPixelBufferUnlockBaseAddress(p,f) ((void)(wire.locked=0))
#define CVPixelBufferRelease(p) assert(!wire.locked)
#define CMSampleBufferCreateForImageBuffer(a,b,c,d,e,f,t,o) ((void)(t),sample(o))
#define usleep(n) ((void)(n))
#define dispatch_group_async(g,q,b) (queued=[(b) copy])
#define dispatch_group_wait(g,t) ((void)(t),0)
#define erhaiIspRenderCal(r,n,w,h,s,b,k,flip,cal,l,cap,awb,gain,dn,...) \
    (observe(flip,dn),erhaiIspRenderCal(r,n,w,h,s,b,k,flip,cal,l,cap,awb,gain,dn,__VA_ARGS__))
#include "CameraIncludes.inc"
#define eldenFocus(c,k,f,lin,rot) (assert((rot)==wire.updated),eldenFocus(c,k,f,lin,rot))

@interface Capture : NSObject {
@public
    unsigned _sensor;
    NSObject *_stateLock, *_lifecycleLock;
    NSUInteger _activeFormatIndex;
    CMTime _frameDuration;
    uint64_t _nextGen;
    _Atomic(uint64_t) _activeGen;
}
@end
@implementation Capture
- (Capture *)stream {return self;}
- (void)sendSampleBuffer:(CMSampleBufferRef)sample discontinuity:(CMIOExtensionStreamDiscontinuityFlags)disc
   hostTimeInNanoseconds:(uint64_t)time {
    assert(sample && time>wire.stamp && wire.held && !wire.locked);
    assert(((disc & CMIOExtensionStreamDiscontinuityFlagTime)!=0)==(wire.sent==0));
    if (disc & CMIOExtensionStreamDiscontinuityFlagSampleDropped) ++wire.dropped;
    assert((yuv[width*height/4]>yuv[width*height*3/4])==wire.updated);
    wire.stamp=time;
    ++wire.sent; ++wire.deliveries;
}
#include "CaptureMethods.inc"
@end

static Capture *stream(unsigned sensor) {
    Capture *s=[Capture new];
    s->_sensor=sensor;
    s->_stateLock=[NSObject new];
    s->_lifecycleLock=[NSObject new];
    s->_frameDuration=CMTimeMake(1,30);
    return s;
}

static void run(Capture *s,Capture *peer) {
    memset(&wire,0,sizeof wire);
    wire.sensor=s->_sensor;
    assert([s startStreamAndReturnError:NULL] && queued);
    NSError *error=nil;
    assert(![peer startStreamAndReturnError:&error] && error.code==EBUSY);
    queued(); queued=nil;
    assert(!wire.held && !wire.locked && wire.leases==wire.releases);
    assert(wire.matched==wire.freed && wire.opens==2 && wire.closes==2 && wire.stops==2);
    assert(wire.lookups==6 && wire.probes==3 && wire.deliveries==62 && wire.dropped==4);
    assert(!atomic_load(&activeSensor) && [s stopStreamAndReturnError:NULL]);
    assert([s startStreamAndReturnError:NULL] && [s stopStreamAndReturnError:NULL]);
    queued(); queued=nil;
    assert(wire.opens==2 && !atomic_load(&activeSensor));
    for (unsigned stop=0;stop<=1;++stop) {
        memset(&wire,0,sizeof wire);
        wire.sensor=s->_sensor;
        dispatch_block_t cancel=^{atomic_store(&s->_activeGen,0);};
        if (stop) afterLease=cancel;
        else duringProbe=cancel;
        assert([s startStreamAndReturnError:NULL]);
        queued(); queued=nil; duringProbe=afterLease=nil;
        assert(!atomic_load(&activeSensor) && wire.stops==1 && wire.closes==1 && !wire.deliveries);
        assert(wire.leases==stop && wire.releases==stop && wire.waits==stop*2 && !wire.held);
        assert(wire.matched==wire.freed);
    }
}

static void input(EldenOrientation *o,uint64_t count,id value,int next) {
    reported=value;
    ErhaiIspDenoiseBuf history={.prevW=width,.prevH=height,.prevValid=1};
    const int change=o->rotate180!=next;
    const unsigned reads=wire.lookups;
    const unsigned fresh=(count%15==0 && count!=o->sampled);
    eldenSampleOrientation(o,count,&history);
    assert(o->rotate180==next && history.prevValid==!change);
    assert(history.prevW==(change?0:width) && history.prevH==(change?0:height));
    assert(wire.lookups==reads+fresh && wire.matched==wire.freed);
}
static void states(void) {
    EldenOrientation front={UINT64_MAX,0}, rear={UINT64_MAX,1};
    input(&front,0,@0,0);
    input(&rear,0,nil,1);
    input(&front,0,@90,0);
    input(&front,14,@90,0);
    input(&front,15,@90,1);
    input(&rear,15,@270,0);
    input(&front,30,@180,1);
    input(&rear,30,@0,0);
    input(&front,45,@270.0,1);
    input(&front,60,@((1ULL<<32)+270),1);
    input(&front,75,@"270",1);
    input(&front,90,@YES,1);
    wire.noMatch=1;
    input(&front,105,@270,1);
    wire.noMatch=0;
    wire.noService=1;
    input(&front,120,@270,1);
    wire.noService=0;
    input(&front,120,@270,1);
    input(&front,135,@270,0);
    input(&front,150,@270,0);
    input(&front,UINT64_MAX,@90,1);
}

// Use the original display selector and publisher. Only the built-in
// screen can supply the angle, even if DP is enumerated first.
static struct {io_service_t service;} gTouch={8};
static unsigned panelAngle, displayList, reject;
static int online(unsigned capacity,CGDirectDisplayID *ids,uint32_t *count) {
    assert(capacity>=2);
    ids[0]=displayList==2 || displayList==3 ? 2 : 1;
    ids[1]=3-ids[0];
    *count=displayList==1 || displayList==2 ? 2 : 1;
    return kCGErrorSuccess;
}
static int publishAngle(io_service_t s,CFStringRef key,CFTypeRef number) {
    assert(s==8 && CFEqual(key,CFSTR("erhai-touch-rotation")));
    if (reject) return KERN_FAILURE;
    reported=(__bridge id)number;
    return KERN_SUCCESS;
}
static void skipLog(const char *reason,...) {(void)reason;}
#define note skipLog
#define CGGetOnlineDisplayList online
#define CGDisplayIsBuiltin(d) ((d)==1)
#define CGDisplayRotation(d) ((d)==1 ? panelAngle : 360-panelAngle)
#define IORegistryEntrySetCFProperty publishAngle
#include "Publisher.inc"

static void hotplug(void) {
    EldenOrientation state={UINT64_MAX,0};
    for (unsigned i=0;i<40;++i) {
        panelAngle=i/4%2 ? 270 : 90;
        displayList=i%4; // panel only, both orders, external only
        int shown=degreesShown(panelDisplay());
        if (displayList==3) assert(shown==-1);
        else assert(shown==(int)panelAngle && pushTouch(shown));
        input(&state,15*i,reported,panelAngle==90);
    }
    reject=1;
    assert(!pushTouch(90) && !pushTouch(90) && pushTouch(90));
    input(&state,600,reported,0);
    reject=0;
    assert(pushTouch(90));
    input(&state,615,reported,1);
    puts("PASS panel-only angle across 40 DP hotplug states and three refused publications");
}

int main(void) {
    @autoreleasepool {
        states();
        hotplug();
        for (unsigned j=0;j<height;++j)
            memset(raw+j*(width*5/4),j<height/2?24:171,width*5/4);
        Capture *front=stream(kSm8750CameraFront), *rear=stream(kSm8750CameraRear);
        run(front,rear); run(rear,front);
        puts("PASS staged CMIO RAW10 on both cameras, 124 deliveries, retries, reconnect, release and mutual exclusion");
    }
}
