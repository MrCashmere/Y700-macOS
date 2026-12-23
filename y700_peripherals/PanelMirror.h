// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
// CoreGraphics is supplied by the status app, or by the offline test.
// A separate process owns only an app-scoped configuration. Never turn
// extended, sleeping, or forced-mirror displays into a new mirror set.
typedef struct {
    CGDirectDisplayID panel, external;
    int angle, panelSource;
} Y7Pair;

static inline int y7SamePair(Y7Pair a,Y7Pair b) {
    return a.panel && a.panel==b.panel && a.external==b.external &&
           a.angle==b.angle && a.panelSource==b.panelSource;
}

static inline Y7Pair y7MirrorPair(void) {
    Y7Pair none={0,0,0,0};
    CGDirectDisplayID ids[3]={0};
    uint32_t n=0;
    if(CGGetOnlineDisplayList(3,ids,&n)!=kCGErrorSuccess || n!=2 ||
       !ids[0] || !ids[1] || ids[0]==ids[1])return none;
    unsigned i=CGDisplayIsBuiltin(ids[0])?0:1;
    CGDirectDisplayID p=ids[i],e=ids[1-i];
    if(!CGDisplayIsBuiltin(p) || CGDisplayIsBuiltin(e) ||
       CGDisplayIsAsleep(p) || CGDisplayIsAsleep(e) ||
       !CGDisplayIsInMirrorSet(p) || !CGDisplayIsInMirrorSet(e) ||
       CGDisplayIsAlwaysInMirrorSet(p) || CGDisplayIsAlwaysInMirrorSet(e))return none;
    CGDirectDisplayID a=CGDisplayMirrorsDisplay(p),b=CGDisplayMirrorsDisplay(e);
    if(!((a==e && !b && CGDisplayIsActive(e)) ||
         (b==p && !a && CGDisplayIsActive(p))))return none;
    double deg=CGDisplayRotation(p);
    if(!(deg>=0 && deg<360) || !CGDisplayIsOnline(p) || !CGDisplayIsOnline(e))return none;
    int angle=(int)(deg+0.5)%360;
    if(angle%90)return none;
    Y7Pair pair={p,e,angle,b==p};
    return pair;
}

// CGCompleteDisplayConfiguration consumes the configuration even on error.
// Check the pair again inside the transaction to catch unplug/rotation races.
static inline int y7MirrorOnce(Y7Pair before) {
    if(!before.panel || before.panelSource)return 0;
    if(!y7SamePair(before,y7MirrorPair()))return -1;
    CGDisplayConfigRef c=NULL;
    if(CGBeginDisplayConfiguration(&c)!=kCGErrorSuccess || !c)return 0;
    if(!y7SamePair(before,y7MirrorPair())){
        CGCancelDisplayConfiguration(c);
        return -1;
    }
    if(CGConfigureDisplayMirrorOfDisplay(c,before.panel,kCGNullDirectDisplay)!=kCGErrorSuccess ||
       CGConfigureDisplayMirrorOfDisplay(c,before.external,before.panel)!=kCGErrorSuccess){
        CGCancelDisplayConfiguration(c);
        return 0;
    }
    return CGCompleteDisplayConfiguration(c,kCGConfigureForAppOnly)==kCGErrorSuccess;
}

// Suppress repeated configuration on failure and on our own display
// notifications. A physical disconnect, or an explicit off/on, rearms it.
typedef struct { CGDirectDisplayID panel,external; } Y7Attempt;
static inline int y7ShouldStart(Y7Attempt *attempt,Y7Pair pair,int enabled,int running) {
    if(enabled && running)return 0; // ignore transient HPD changes while held
    if(!enabled || (attempt->external && (!CGDisplayIsOnline(attempt->external) ||
                                        !CGDisplayIsOnline(attempt->panel))))
        *attempt=(Y7Attempt){0,0};
    if(!enabled || !pair.panel || pair.panelSource ||
       (pair.panel==attempt->panel && pair.external==attempt->external))return 0;
    *attempt=(Y7Attempt){pair.panel,pair.external};
    return 1;
}

// One transaction per helper. The application-only mirror expires on exit.
// Rotation and a temporary loss of the pair during a mode change are normal.
// Only the pre-commit stability check needs an exact match of the angle.
static inline int y7HoldPanel(int (*ready)(void),int (*hasSignal)(void),
                              void (*pauseTick)(void),void (*pauseHeld)(void)) {
    Y7Pair last={0,0,0,0};
    int stable=0;
    for(int tick=0;tick<32;tick++){
        if(!ready())return 1;
        Y7Pair pair=y7MirrorPair();
        if(pair.panel && pair.panelSource)return 3;
        stable=y7SamePair(pair,last)?stable+1:0;
        last=pair;
        if(stable>=8)break;
        pauseTick();
    }
    if(stable<8)return 2;
    if(!ready())return 1;
    if(!hasSignal())return 2;
    int applied=y7MirrorOnce(last);
    if(applied<0)return 2;
    if(!applied)return 4;
    int held=0,missing=0;
    for(;;){
        if(held)pauseHeld();else pauseTick();
        if(!ready())return 1;
        Y7Pair pair=y7MirrorPair();
        if(pair.panel && (pair.panel!=last.panel || pair.external!=last.external))
            return held?0:5;
        if(pair.panel && pair.panelSource){
            held=1;
            missing=0;
            continue;
        }
        if(++missing>=(held?3:8))return held && !pair.panel?0:5;
    }
}
