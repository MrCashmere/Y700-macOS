// SPDX-License-Identifier: BSD-2-Clause-Patent
// The existing GPR client and playback ring switch graphs in place. The
// DP worker retains the original clock/mapping until the last undo reply.
y700dpa::Graph displayGraph;
bool dpOffer, dpClaim, dpUncertain, dpPaused;
bool usingDp;
static_assert(periodFrames==y700dpa::frames && slots==y700dpa::slots && depth==y700dpa::depth);
bool displayOutput() {
    return __atomic_load_n(&dpOffer,__ATOMIC_ACQUIRE) && !usingHP();
}
bool displayPaused() {
    return __atomic_load_n(&dpPaused,__ATOMIC_ACQUIRE) && !usingHP();
}
// 0 withdraw, 1 start/resume, 2 drain for retime without opening speakers.
bool offerDisplay(unsigned action) {
    if (!lock) return action!=1;
    IOLockLock(lock);
    const bool pause=action==2;
    const bool enable=pause ? dpOffer : action==1;
    const bool changed=dpOffer!=enable;
    const bool headphones=usingHP();
    if (changed || pause!=dpPaused) {
        __atomic_store_n(&dpPaused,pause,__ATOMIC_RELEASE);
        __atomic_store_n(&dpOffer,enable,__ATOMIC_RELEASE);
        if (!headphones && requested) ++playbackEpoch;
        wake();
    }
    const bool done=action==1 || !dpClaim;
    // Worker.inc republishes the current source when the jack is removed.
    auto notify=changed && !headphones ? routeNotice : nullptr;
    IOLockUnlock(lock);
    if (notify) notify(0);
    return done;
}
void releaseDisplay() {
    IOLockLock(lock);
    dpClaim=false;
    IOLockUnlock(lock);
    usingDp=false;
}
bool openDisplay(uint32_t epoch) {
    IOLockLock(lock);
    usingDp=dpClaim=dpOffer && !dpPaused && !usingHP() && requested && epoch==playbackEpoch;
    IOLockUnlock(lock);
    if (!usingDp) return false;
    if (!preparePcmWindow() ||
        !displayGraph.init({static_cast<int16_t *>(pcmAt(0)),pcmIova,pcmDirectionBytes},
                           0x1000+(generation++%255)*0x200)) {
        releaseDisplay();
        return false;
    }
    seq=displayGraph.seq;
    pump={};
    hpRamp=960;
    cleaning=priming=primeHaveBase=readyNotified=false;
    started=true;
    setStreaming(false);
    service->setProperty("PlaybackRoute","DisplayPort LPCM 48 kHz");
    return true;
}
