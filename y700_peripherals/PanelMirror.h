// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
// CoreGraphics is supplied by the status app, or by the offline test.
// Only an explicitly requested trial in a short-lived child may configure
// displays. Never promote an extended desktop to a mirror.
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
    if(!(deg==0 || deg==90 || deg==180 || deg==270) ||
       !CGDisplayIsOnline(p) || !CGDisplayIsOnline(e))return none;
    Y7Pair pair={p,e,(int)deg,b==p};
    return pair;
}

// CGCompleteDisplayConfiguration consumes the configuration even on error.
// Check the pair again inside the transaction to catch unplug/rotation races.
static inline int y7MirrorOnce(Y7Pair before) {
    if(!before.panel || before.panelSource || !y7SamePair(before,y7MirrorPair()))return 0;
    CGDisplayConfigRef c=NULL;
    if(CGBeginDisplayConfiguration(&c)!=kCGErrorSuccess || !c)return 0;
    if(!y7SamePair(before,y7MirrorPair()) ||
       CGConfigureDisplayMirrorOfDisplay(c,before.panel,kCGNullDirectDisplay)!=kCGErrorSuccess ||
       CGConfigureDisplayMirrorOfDisplay(c,before.external,before.panel)!=kCGErrorSuccess){
        CGCancelDisplayConfiguration(c);
        return 0;
    }
    return CGCompleteDisplayConfiguration(c,kCGConfigureForAppOnly)==kCGErrorSuccess;
}

// The caller sleeps between samples and returns false on parent exit or
// session loss. App-only changes expire when this child exits, including on
// cancellation or failure. Never retry a rejected or ineffective transaction.
static inline int y7RunTrial(int (*ready)(void),void (*pauseTick)(void)) {
    Y7Pair last={0,0,0,0};
    int stable=0;
    for(int tick=0;tick<360;tick++){
        if(!ready())return 1;
        Y7Pair pair=y7MirrorPair();
        stable=y7SamePair(pair,last)?stable+1:0;
        last=pair;
        if(stable>=8)break;
        pauseTick();
    }
    if(stable<8)return 2;
    if(last.panelSource)return 3;
    if(!ready())return 1;
    if(!y7MirrorOnce(last))return 4;
    last.panelSource=1;
    // Allow a short settling period. Do not accept a changed panel, angle,
    // replacement display or a different desktop arrangement as success.
    for(int i=0;i<8;i++){
        if(!ready())return 1;
        pauseTick();
        Y7Pair pair=y7MirrorPair();
        if(y7SamePair(last,pair))break;
        if((pair.panel && (pair.angle!=last.angle || pair.external!=last.external ||
                           pair.panel!=last.panel)) || i==7)return 5;
    }
    for(int i=0;i<260;i++){
        if(!ready() || !y7SamePair(last,y7MirrorPair()))return 1;
        pauseTick();
    }
    return 0;
}
