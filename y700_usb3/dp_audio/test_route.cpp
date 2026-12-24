// SPDX-License-Identifier: BSD-2-Clause-Patent
// Exercise the production route handshake independently of IOKit.
#include "Graph.h"
#include <cassert>
#include <cstdio>
namespace {
constexpr auto periodFrames=480,slots=16,depth=4;
constexpr uint32_t pcmIova=y700dpa::pcmIova, pcmDirectionBytes=y700dpa::playbackBytes;
int16_t samples[pcmDirectionBytes/2];
int *lock;
bool requested,started,priming,primeHaveBase,readyNotified,cleaning,hp;
unsigned playbackEpoch, generation,hpRamp,updates;
ArSeq seq;
ArPump pump;
void IOLockLock(int *p) {assert(p && !*p); ++*p;}
void IOLockUnlock(int *p) {assert(*p==1); --*p;}
void wake() {}
void notify(unsigned) {assert(!*lock); ++updates;}
void (*routeNotice)(unsigned)=notify;
bool usingHP() {return hp;}
bool preparePcmWindow() {return true;}
void *pcmAt(unsigned n) {assert(!n); return samples;}
void setStreaming(bool on) {assert(!on);}
struct Service {void setProperty(const char *,const char *) {}} instance,*service=&instance;
#include "../../y700_headset/DisplayAudio.inc"
}
int main() {
    assert(!offerDisplay(1));
    int mutex=0;
    lock=&mutex;
    requested=true;
    assert(offerDisplay(1) && displayOutput() && updates==1);
    assert(!openDisplay(0) && openDisplay(1) && started && seq.context==&displayGraph);
    assert(!offerDisplay(2) && displayPaused() && updates==1 && playbackEpoch==2);
    releaseDisplay();
    assert(offerDisplay(2) && !openDisplay(2));
    assert(offerDisplay(1) && !displayPaused() && openDisplay(3));
    assert(!offerDisplay(0) && !displayOutput());
    releaseDisplay();
    assert(offerDisplay(0) && updates==2);
    hp=true;
    assert(offerDisplay(1) && !displayOutput() && !openDisplay(playbackEpoch));
    assert(offerDisplay(0) && playbackEpoch==4 && !mutex);
    puts("PASS DP playback claim, drain, silent retime, replug and analog priority");
}
