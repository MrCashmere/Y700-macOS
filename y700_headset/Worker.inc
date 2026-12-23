// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Included in the private namespace of the single ErhaiAudio GPR worker.
bool blocked, drained, wantOutput, wantInput;
unsigned currentPort, currentJack, hpRamp;
using RouteNotice=void (*)(unsigned);
RouteNotice routeNotice;
bool usingHP() { return __atomic_load_n(&currentJack,__ATOMIC_ACQUIRE)!=0; }
int changeRoute(unsigned pause,unsigned port,unsigned jack) {
    IOLockLock(lock);
    if(pause==2 && (wantOutput || wantInput)) {
        IOLockUnlock(lock);
        return 2;
    }
    bool changed=false;
    if(pause) {
        blocked=true; drained=false;
        requested=false;
        ++playbackEpoch;
        erhaicapture::requestLocked(false);
        wake();
        uint64_t limit;
        clock_interval_to_deadline(5000,kMillisecondScale,&limit);
        while(!drained && IOLockSleepDeadline(lock,&drained,limit,THREAD_UNINT)!=THREAD_TIMED_OUT) {}
        if(drained) {
            if(pause==3) erhai::invalidateCodec();
            IOLockUnlock(lock);
            return 1;
        }
        // No switch writes have been made. Restore the previous request.
    } else {
        changed=currentPort!=port || __atomic_load_n(&currentJack,__ATOMIC_RELAXED)!=jack;
        currentPort=port;
        __atomic_store_n(&currentJack,jack,__ATOMIC_RELEASE);
    }
    blocked=false;
    requested=wantOutput;
    if(requested) ++playbackEpoch;
    erhaicapture::requestLocked(wantInput);
    auto notify=routeNotice;
    wake();
    IOLockUnlock(lock);
    if(pause) return 0;
    if(!changed) return 1;
    service->setProperty("Y700AnalogPort",port,32);
    service->setProperty("Y700AnalogJack",jack,32);
    if(notify) notify(jack);
    return 1;
}
