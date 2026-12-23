// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Standalone C11 model. All display calls are local functions, with no CG link.
#include <assert.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint32_t CGDirectDisplayID;
typedef struct Transaction { int open; } *CGDisplayConfigRef;
enum { kCGErrorSuccess=0, kCGNullDirectDisplay=0, kCGConfigureForAppOnly=0 };
enum { PANEL=1, DP=2, EXTRA=3 };
typedef struct {
    int builtIn, online, asleep, mirror, permanent, active;
    CGDirectDisplayID source;
    double angle;
} Display;
enum Fault { OK, BEGIN_ERROR, BEGIN_NULL, UNMIRROR_ERROR, MIRROR_ERROR,
             COMMIT_ERROR, UNPLUG_AT_BEGIN, ROTATE_AT_BEGIN };
static struct {
    Display screen[4];
    CGDirectDisplayID ids[3];
    uint32_t count;
    int listError, noSignal, tick, readyCalls, quitAt, cancelBeforeBegin, commitAt, delay;
    int begins, changes, commits, cancels;
    struct Transaction tx;
    enum Fault fault;
    void (*onTick)(void);
} sim;

static void setSource(unsigned primary) {
    sim.screen[PANEL].source=primary==DP?DP:0;
    sim.screen[DP].source=primary==PANEL?PANEL:0;
    sim.screen[PANEL].active=primary==PANEL;
    sim.screen[DP].active=primary==DP;
}
static void reset(void) {
    memset(&sim,0,sizeof(sim));
    sim.count=2;
    sim.ids[0]=PANEL;
    sim.ids[1]=DP;
    sim.ids[2]=EXTRA;
    sim.screen[PANEL].builtIn=1;
    sim.screen[PANEL].angle=90;
    for(unsigned id=PANEL;id<=EXTRA;id++)
        sim.screen[id].mirror=sim.screen[id].online=1;
    sim.quitAt=600;
    sim.delay=1;
    setSource(DP);
}
static int CGGetOnlineDisplayList(uint32_t capacity,CGDirectDisplayID *ids,uint32_t *count) {
    assert(capacity>=3 && ids && count && sim.count<=3);
    if(sim.listError)return 1;
    *count=sim.count;
    memcpy(ids,sim.ids,sim.count*sizeof(*ids));
    return kCGErrorSuccess;
}
static Display display(CGDirectDisplayID id) {
    assert(id>=PANEL && id<=EXTRA);
    return sim.screen[id];
}
static int CGDisplayIsBuiltin(unsigned id){return display(id).builtIn;}
static int CGDisplayIsAsleep(unsigned id){return display(id).asleep;}
static int CGDisplayIsInMirrorSet(unsigned id){return display(id).mirror;}
static int CGDisplayIsAlwaysInMirrorSet(unsigned id){return display(id).permanent;}
static int CGDisplayIsActive(unsigned id){return display(id).active;}
static int CGDisplayIsOnline(unsigned id){return display(id).online;}
static unsigned CGDisplayMirrorsDisplay(unsigned id){return display(id).source;}
static double CGDisplayRotation(unsigned id){return display(id).angle;}

static int CGBeginDisplayConfiguration(CGDisplayConfigRef *c) {
    assert(c && !*c && !sim.tx.open && !sim.begins);
    ++sim.begins;
    if(sim.fault==BEGIN_ERROR)return 1;
    if(sim.fault==BEGIN_NULL)return 0;
    sim.tx.open=1;
    *c=&sim.tx;
    if(sim.fault==UNPLUG_AT_BEGIN)sim.count=1;
    if(sim.fault==ROTATE_AT_BEGIN)sim.screen[PANEL].angle=180;
    return 0;
}
static int CGConfigureDisplayMirrorOfDisplay(CGDisplayConfigRef c,unsigned id,unsigned primary) {
    assert(c==&sim.tx && c->open);
    ++sim.changes;
    if(sim.changes==1){
        assert(id==PANEL && primary==kCGNullDirectDisplay);
        return sim.fault==UNMIRROR_ERROR;
    }
    assert(sim.changes==2 && id==DP && primary==PANEL);
    return sim.fault==MIRROR_ERROR;
}
static int CGCancelDisplayConfiguration(CGDisplayConfigRef c) {
    assert(c==&sim.tx && c->open && !sim.commits && !sim.cancels);
    ++sim.cancels;
    c->open=0;
    return 0;
}
static int CGCompleteDisplayConfiguration(CGDisplayConfigRef c,int options) {
    assert(c==&sim.tx && c->open && options==kCGConfigureForAppOnly);
    assert(sim.changes==2 && !sim.commits && !sim.cancels);
    c->open=0;  // CG consumes this handle even on error.
    ++sim.commits;
    sim.commitAt=sim.tick;
    return sim.fault==COMMIT_ERROR;
}
#include "PanelMirror.h"

static int ready(void) {
    ++sim.readyCalls;
    if(sim.cancelBeforeBegin && sim.readyCalls==10)return 0;
    return sim.tick!=sim.quitAt;
}
static int signalPresent(void){return !sim.noSignal;}
static void tick(void) {
    assert(!sim.tx.open);
    ++sim.tick;
    if(sim.commits && sim.tick==sim.commitAt+sim.delay)setSource(PANEL);
    if(sim.onTick)sim.onTick();
}
static void trial(int result,int begins,int changes,int commits,int cancels) {
    assert(y7HoldPanel(ready,signalPresent,tick,tick)==result);
    assert(!sim.tx.open && sim.begins==begins && sim.changes==changes &&
           sim.commits==commits && sim.cancels==cancels);
}
static void reject(void) {
    assert(!y7MirrorPair().panel);
    assert(y7MirrorOnce((Y7Pair){PANEL,DP,90,0})<=0);
    assert(!sim.begins);
}
static void topology(void) {
    for(int reverse=0;reverse<=1;reverse++)for(int angle=0;angle<360;angle+=90){
        reset();
        sim.ids[reverse]=PANEL;
        sim.ids[1-reverse]=DP;
        sim.screen[PANEL].angle=angle;
        sim.screen[DP].angle=270;
        Y7Pair expected={PANEL,DP,angle,0};
        assert(y7SamePair(expected,y7MirrorPair()));
        // Software mirrors may still have two drawable displays.
        sim.screen[PANEL].active=1;
        assert(y7SamePair(expected,y7MirrorPair()));
        trial(1,1,2,1,0);
        assert(sim.commitAt==8 && sim.tick==600);
        expected.panelSource=1;
        assert(y7SamePair(expected,y7MirrorPair()));
        assert(!y7MirrorOnce(expected));
    }
    reset();sim.listError=1;reject();
    for(unsigned n=0;n<=3;n++)if(n!=2){reset();sim.count=n;reject();}
    reset();sim.ids[1]=PANEL;reject();
    reset();sim.ids[0]=0;reject();
    reset();sim.screen[PANEL].builtIn=0;reject();
    reset();sim.screen[DP].builtIn=1;reject();
    for(unsigned id=PANEL;id<=DP;id++){
        reset();sim.screen[id].online=0;reject();
        reset();sim.screen[id].asleep=1;reject();
        reset();sim.screen[id].mirror=0;reject();
        reset();sim.screen[id].permanent=1;reject();
        reset();setSource(id);sim.screen[id].active=0;reject();
    }
    reset();sim.screen[PANEL].source=EXTRA;reject();
    reset();sim.screen[DP].source=PANEL;reject();
    reset();sim.screen[PANEL].source=0;reject();
    reset();sim.screen[PANEL].angle=89.99;assert(y7MirrorPair().angle==90);
    reset();sim.screen[PANEL].angle=88.0;reject();
    reset();sim.screen[PANEL].angle=NAN;reject();
    reset();sim.screen[PANEL].angle=360;reject();
    reset();setSource(PANEL);trial(3,0,0,0,0);
    reset();setSource(0);sim.screen[PANEL].mirror=sim.screen[DP].mirror=0;
    trial(2,0,0,0,0);
    assert(sim.tick==32);
}
static void faults(void) {
    reset();sim.noSignal=1;trial(2,0,0,0,0);
    reset();sim.fault=BEGIN_ERROR;trial(4,1,0,0,0);
    reset();sim.fault=BEGIN_NULL;trial(4,1,0,0,0);
    reset();sim.fault=UNPLUG_AT_BEGIN;trial(2,1,0,0,1);
    reset();sim.fault=ROTATE_AT_BEGIN;trial(2,1,0,0,1);
    reset();sim.fault=UNMIRROR_ERROR;trial(4,1,1,0,1);
    reset();sim.fault=MIRROR_ERROR;trial(4,1,2,0,1);
    reset();sim.fault=COMMIT_ERROR;trial(4,1,2,1,0);
    reset();sim.delay=9;trial(5,1,2,1,0);
    assert(sim.tick==sim.commitAt+8);
    reset();sim.delay=8;trial(1,1,2,1,0);
}
static void rotateBefore(void){if(sim.tick==5)sim.screen[PANEL].angle=270;}
static void plugIn(void){if(sim.tick==12)sim.count=2;}
static void unstable(void){sim.screen[PANEL].angle=sim.tick%2?90:270;}
static void rotateAfter(void){if(sim.commits)sim.screen[PANEL].angle=0;}
static void replaceAfter(void){if(sim.commits){sim.ids[1]=EXTRA;sim.screen[EXTRA].source=PANEL;}}
static void detachAfter(void){if(sim.commits)sim.count=1;}
static void readFailure(void){if(sim.commits)sim.listError=1;}
static void userRestore(void){if(sim.tick==30)setSource(DP);}
static void disconnect(void){if(sim.tick==30)sim.count=1;}
static void userRotate(void){if(sim.tick==30)sim.screen[PANEL].angle=180;}
static void transitions(void) {
    reset();sim.quitAt=0;trial(1,0,0,0,0);
    reset();sim.quitAt=6;trial(1,0,0,0,0);
    reset();sim.cancelBeforeBegin=1;
    trial(1,0,0,0,0);
    reset();sim.count=1;sim.onTick=plugIn;trial(1,1,2,1,0);
    assert(sim.commitAt==20);
    reset();sim.onTick=unstable;trial(2,0,0,0,0);
    reset();sim.onTick=rotateBefore;trial(1,1,2,1,0);
    assert(sim.commitAt==13);
    reset();sim.onTick=rotateAfter;trial(1,1,2,1,0);
    reset();sim.onTick=replaceAfter;trial(5,1,2,1,0);
    reset();sim.onTick=detachAfter;trial(5,1,2,1,0);
    reset();sim.onTick=readFailure;trial(5,1,2,1,0);
    reset();sim.quitAt=9;trial(1,1,2,1,0);
    reset();sim.quitAt=30;trial(1,1,2,1,0);
    reset();sim.onTick=userRestore;trial(5,1,2,1,0);assert(sim.tick==32);
    reset();sim.onTick=disconnect;trial(0,1,2,1,0);assert(sim.tick==32);
    reset();sim.onTick=userRotate;trial(1,1,2,1,0);assert(sim.tick==600);
}
static void changeMode(void) {
    sim.listError=sim.tick==44 || sim.tick==45;
    if(sim.tick==46)sim.screen[PANEL].angle=270;
    if(sim.tick==100)setSource(DP);
    if(sim.tick==101)setSource(PANEL);
}
static void policy(void){
    reset();
    Y7Pair pair=y7MirrorPair();
    Y7Attempt a={0,0};
    assert(!y7ShouldStart(&a,pair,0,0));
    assert(!y7ShouldStart(&a,pair,1,1));
    assert(y7ShouldStart(&a,pair,1,0));
    assert(!y7ShouldStart(&a,pair,1,0));
    sim.screen[PANEL].angle=270;
    assert(!y7ShouldStart(&a,y7MirrorPair(),1,0));
    setSource(PANEL);
    assert(!y7ShouldStart(&a,y7MirrorPair(),1,1));
    sim.screen[DP].online=0;
    assert(!y7ShouldStart(&a,y7MirrorPair(),1,1) && a.external==DP);
    assert(!y7ShouldStart(&a,y7MirrorPair(),1,0));
    sim.screen[DP].online=1;
    assert(!y7ShouldStart(&a,y7MirrorPair(),1,0));
    setSource(DP);
    assert(y7ShouldStart(&a,y7MirrorPair(),1,0));
    assert(!y7ShouldStart(&a,pair,0,1));
    assert(y7ShouldStart(&a,pair,1,0));
    reset();sim.onTick=changeMode;trial(1,1,2,1,0);assert(sim.tick==600);
}
int main(void) {
    policy();
    topology();
    faults();
    transitions();
    puts("PASS panel mirror: topology, rotation, one app-only transaction, rollback, readback, cancellation and sustained mirror across rotation/mode changes");
    return 0;
}
