// SPDX-License-Identifier: GPL-2.0-only
// Inside namespace erhai in the staged CaptureHardware.cpp.
static bool hpSdw, hpCodec;
static void hpDelay(unsigned us) {
    if(us>=1000) IOSleep((us+999)/1000);
    else IODelay(us);
}
int headphonesOn(void *owner) {
    auto *s=static_cast<IOService *>(owner);
    if(int rc=prepareCodec(owner)) return rc;
    hpTouched=true;
    if(!y700audio::rxPath(rxMacro,true)) return fail(s,"HPH RX path readback");
    hpSdw=true;
    if(!rxBus.headphones(true)) return fail(s,"HPH RX SoundWire");
    hpCodec=true;
    if(!y700audio::codec(txBus,true,hpDelay)) return fail(s,"HPH codec readback");
    bits(rxMacro,0x400,16,0);
    bits(rxMacro,0x4c0,16,0);
    s->setProperty("Y700HeadphonesActive",kOSBooleanTrue);
    return 0;
}
int headphonesOff(void *owner) {
    bool ok=true;
    if(hpTouched) {
        bits(rxMacro,0x400,16,16);
        bits(rxMacro,0x4c0,16,16);
        IOSleep(7);
        if(hpCodec) ok &= y700audio::codec(txBus,false,hpDelay);
        if(hpSdw) ok &= rxBus.headphones(false);
        ok &= y700audio::rxPath(rxMacro,false);
        hpTouched=hpCodec=hpSdw=false;
    }
    static_cast<IOService *>(owner)->setProperty("Y700HeadphonesActive",kOSBooleanFalse);
    if(!online && !controlsTouched) releaseCodec();
    return ok?0:-5;
}
// The DSP worker has acknowledged graph shutdown. Revalidate supply votes,
// reset and analogue preparation on next use, never from a timer callback.
void invalidateCodec() {
    if(!online && !hpTouched && !clocksOn) railsOn=resetReleased=codecPrepared=false;
}
