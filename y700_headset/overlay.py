#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Derive the Y700-specific audio objects in a temporary tree (macOS host)."""
import shutil, subprocess, sys, tempfile
from pathlib import Path

here=Path(__file__).resolve().parent
repo=here.parent/'y700-macos'
drivers=repo/'drivers'
audio=drivers/'soc/audio'
mic=drivers/'soc/audio-input'
src=audio/'Sm8750Audio'
work=here.parent.parent/'work'

def one(s,a,b):
    if s.count(a)!=1: raise ValueError(f'expected one {a!r} in baseline, found {s.count(a)}')
    return s.replace(a,b)

def graphs(out):
    # Reuse the exact stereo MI2S adaptation that produced the installed speakers.
    for n in ['AudioSequence.h','Sm8750AudioReach.h','ErhaiAudioBoard.h']:
        shutil.copyfile(work/n,out/n)
    h=(out/'AudioSequence.h').read_text()
    (out/'AudioSequence.h').write_text(one(h,'const ArStep *ar_speaker_steps(unsigned *count);',
        'const ArStep *ar_speaker_steps(unsigned *count);\nconst ArStep *y700_hp_steps(unsigned *count);'))
    g=(work/'Sm8750AudioReach.c').read_text()
    op=g[g.index('uint32_t ar_open_speaker_device'):g.index('uint32_t ar_open_playback_stream_to(')]
    hp=op.replace('ar_open_speaker_device','y700_open_hp').replace('AR_MOD_TDM_SINK','0x07001023u')
    hp=hp.replace('DIR_TX','DIR_RX').replace('POS_STREAM','POS_GLOBAL_DEV')
    cfg=g[g.index('uint32_t ar_config_mic_device'):g.index('/* PCM output format')]
    hp+=cfg.replace('ar_config_mic_device','y700_config_hp').replace('AR_IID_MIC_DMA','AR_IID_SPK_TDM').replace('put32(&w, CODEC_TX3);','put32(&w, 1u);')
    (out/'Sm8750AudioReach.c').write_text(g+hp)
    seq=(work/'AudioSequence.c').read_text()
    # HPH clocks are held by the shared SoundWire owner in CapturePipeline.
    seq+='''
uint32_t y700_open_hp(uint8_t *,uint32_t,uint32_t,uint32_t);
uint32_t y700_config_hp(uint8_t *,uint32_t,uint32_t,uint32_t,const ArFormat *,uint32_t);
static uint32_t open_hp(const ArSeq *s,uint8_t *o,uint32_t c,uint32_t t) {
    return y700_open_hp(o,c,s->port,t);
}
static uint32_t hp_cfg(const ArSeq *s,uint8_t *o,uint32_t c,uint32_t t) {
    return y700_config_hp(o,c,s->port,t,&plan(s)->slots,3);
}
const ArStep *y700_hp_steps(unsigned *count) {
#define open_dev open_hp
#define dev_tdm hp_cfg
    static const ArStep hp[]={SPEAKER_GRAPH_STEPS};
#undef open_dev
#undef dev_tdm
    *count=sizeof(hp)/sizeof(*hp);
    return hp;
}
'''
    (out/'AudioSequence.c').write_text(seq)

def codec(out):
    subprocess.run([sys.executable,mic/'board-header.py',repo/'boards/erhai/board.toml',out/'ErhaiMicBoard.h'],check=True)
    h=(out/'ErhaiMicBoard.h').read_text()
    h=one(h,'adc_gain = 0xd;', 'adc_gain = 0xc;')
    h=one(h,'constexpr Path paths[] = {{1, 1, 1, 0}, {5, 4, 3, 1}};', '''
extern "C" bool y700_external_mic();
constexpr Path internal[]={{1,1,1,0},{4,2,4,1}};
constexpr Path external[]={{2,2,2,0}};
constexpr unsigned biasCode[]={20,34,16,20}; // 2, 2.7, 1.8, 2 V per SKU2
struct Paths {
    const Path *begin() const { return y700_external_mic()?external:internal; }
    const Path *end() const { return y700_external_mic()?external+1:internal+2; }
};
constexpr Paths paths{};
inline unsigned swrInput(unsigned adc) { return y700_external_mic()?5:adc; }
''')
    (out/'ErhaiMicBoard.h').write_text(h)
    w=(mic/'Wcd9390.cpp').read_text()
    w=one(w,'(micboard::micbias_mv-1000)/50)) return false;', 'micboard::biasCode[i])) return false;')
    w=one(w,'((micboard::micbias_mv-1000)/50)', 'micboard::biasCode[path.bias-1]')
    (out/'Wcd9390.cpp').write_text(w)
    shutil.copyfile(mic/'Wcd9390.h',out/'Wcd9390.h')
    h=(mic/'SoundWire.h').read_text().replace('../audio/Hardware.h','Hardware.h')
    (out/'SoundWire.h').write_text(one(h,'bool stream(bool enable);','bool stream(bool enable);\n    bool headphones(bool);'))
    s=(mic/'SoundWire.cpp').read_text()
    (out/'SoundWire.cpp').write_text(s+'\nnamespace erhai {\n#include "RxSdw.inc"\n}\n')
    s=(mic/'CaptureHardware.cpp').read_text()
    s=one(s,'int captureHardwareOn(void *owner) {','static int prepareCodec(void *owner) {')
    s=one(s,'if (online) return 0;\n    if (clocksOn) return -16;', 'if (online || hpTouched) return 0;\n    if (clocksOn) return -16;')
    s=one(s,'    controlsTouched=true;', '''    return 0;
}
int captureHardwareOn(void *owner) {
    if(online) return 0;
    auto *s=static_cast<IOService *>(owner);
    if(int rc=prepareCodec(owner)) return rc;
    controlsTouched=true;''')
    a=s.index('    if ((txBus.version>>24)')
    b=s.index('    if (online) {',a)
    release=s[a:b]
    s=s[:a]+'    if(!hpTouched) releaseCodec();\n'+s[b:]
    s=one(s,'    if (decimatorsOn) disableDecimators();','    int error=0;\n    if (decimatorsOn) disableDecimators();')
    s=s.replace('if (!txBus.stream(false)) return fail','if (!txBus.stream(false)) error=fail')
    s=s.replace('if (!setWcdCapture(txBus,false)) return fail','if (!setWcdCapture(txBus,false)) error=fail')
    s=one(s,'    return 0;\n}\n}\n','    return error;\n}\n}\n')
    s=one(s,'static int prepareCodec', 'static bool hpTouched;\nstatic void releaseCodec() {\n    if(!clocksOn) return;\n'+release+'}\nstatic int prepareCodec')
    s=one(s,'bits(txMacro,mux,15,p.adc);','bits(txMacro,mux,15,micboard::swrInput(p.adc));')
    s=one(s,'(txMacro.read(mux)&15)!=p.adc','(txMacro.read(mux)&15)!=micboard::swrInput(p.adc)')
    s=one(s,'"ADC1/ADC4 and DEC0/DEC1 active"','micboard::y700_external_mic()?"AMIC2 ADC2 SWR_MIC5 DEC0":"AMIC1/4 ADC1/ADC2 and DEC0/DEC1 active"')
    (out/'CaptureHardware.cpp').write_text('#include "Codec.h"\n'+s+'\nnamespace erhai {\n#include "Headphones.inc"\n}\n')

def pipeline(out):
    s=(audio/'CapturePipeline.cpp').read_text()
    s=one(s,'bool want, attempted,','bool needRx, rxFailed, borrowed;\nbool want, attempted,')
    s=one(s,'void closeClocks() {','void closeClocks() {\n    if(needRx && !dspLost) { borrowed=true; idle(); return; }')
    s=one(s,'void openClocks() {','void openClocks() {\n    borrowed=false;')
    s=one(s,'ar_mic_defaults(&plan);','ar_mic_defaults(&plan);\n    if(y700_external_mic()) {plan.device.channels=1;plan.stream.channels=1;plan.channel_mask=1;}')
    s=one(s,'    clocksHeld=false;\n    graphLeft.reset();','    clocksHeld=borrowed=rxFailed=false;\n    graphLeft.reset();')
    s=one(s,'if(!preparePcmWindow()) {','if(!preparePcmWindow()) {\n        rxFailed=needRx;')
    s=one(s,'answer.data_bytes/(channels*sizeof(int16_t))','answer.data_bytes/(plan.stream.channels*sizeof(int16_t))')
    s=one(s,'        memcpy(fifo[wr],src,first*sizeof(fifo[0]));','''        if(plan.stream.channels==1) {
            auto mono=static_cast<const int16_t *>(src);
            for(unsigned i=0;i<n;++i) {
                auto &f=fifo[(wr+i)%fifoFrames];
                f[0]=f[1]=mono[i];
            }
        } else {
        memcpy(fifo[wr],src,first*sizeof(fifo[0]));''')
    s=one(s,'        wr=(wr+n)%fifoFrames;', '        }\n        wr=(wr+n)%fifoFrames;')
    s=s.replace('pump.last_slot*periodBytes','pump.last_slot*pump.period_bytes').replace('unsigned(slot)*periodBytes),periodBytes','unsigned(slot)*pump.period_bytes),pump.period_bytes')
    s=one(s,'slots,periodBytes,depth,500','slots,periodFrames*plan.stream.channels*sizeof(int16_t),depth,500')
    s=one(s,'bool needsStartLocked() { return want && (!attempted || openedEpoch!=epoch); }','''
bool needsStartLocked() {
    return (needRx && !clocksHeld && !rxFailed) || (want && (!attempted || openedEpoch!=epoch));
}
bool rxPower(bool requested) {
    if(!requested) rxFailed=false;
    needRx=requested;
    if(!needRx && borrowed && phase==Idle) { borrowed=false; closeClocks(); }
    return clocksHeld && !dspLost;
}
bool powerFailed() { return rxFailed; }
''')
    s=one(s,'if(left.uncertain || !stillWanted())','if(left.uncertain) rxFailed=needRx;\n        if(left.uncertain || (!stillWanted() && !needRx))')
    s=one(s,'if(!stillWanted() && clocks.state==ArSeqIdle)','if(!needRx && !stillWanted() && clocks.state==ArSeqIdle)')
    s=one(s,'clocksLeft.closed(clocks);\n            idle();','rxFailed=needRx;\n            clocksLeft.closed(clocks);\n            idle();')
    (out/'CapturePipeline.cpp').write_text('extern "C" bool y700_external_mic();\n'+s)

def worker(out):
    s=(audio/'ErhaiAudio.cpp').read_text()
    s=one(s,'void linkState(', '#include "Worker.inc"\nvoid linkState(')
    s=one(s,'    const bool wasOut=requested;','''    wantOutput=out; wantInput=input;
    if(blocked) { IOLockUnlock(lock); return; }
    const bool wasOut=requested;''')
    s=one(s,'const int32_t gain=muted?0:erhai_output_volume_q15(int(vol));',
          'const int32_t gain=muted?0:erhai_output_volume_q15(int(vol))/(usingHP()?4:1);')
    s=one(s,'    for(unsigned j=0;j<n;++j) {','''    for(unsigned j=0;j<n;++j) {
        // First 20 ms on headphones fade in from silence, only on real PCM.
        if(hpRamp<960) ++hpRamp;
        const int32_t frameGain=hpRamp==960?gain:(gain*int(hpRamp))/960;''')
    s=s.replace('stereo[2*j],gain)', 'stereo[2*j],frameGain)').replace('stereo[2*j+1],gain)', 'stereo[2*j+1],frameGain)')
    s=one(s,'    ar_speaker_defaults(&plan);','    ar_speaker_defaults(&plan);\n    hpRamp=usingHP()?0:960;')
    s=one(s,'plan.amps_on=ampsOnJob; plan.amps_off=ampsOffJob;','''plan.amps_on=ampsOnJob; plan.amps_off=ampsOffJob;
    if(usingHP()) {
        plan.slots.bits=16;
        plan.owner=service;
        plan.amps_on=[](void *p){ return runHardwareAction(headphonesOn,p); };
        plan.amps_off=[](void *p){ return runHardwareAction(headphonesOff,p); };
    }''')
    s=one(s,'if(!preparePlaybackHardware())','if(!(usingHP()?preparePcmWindow():preparePlaybackHardware()))')
    s=s.replace('if(amps.probeAtOpen())','if(!usingHP() && amps.probeAtOpen())')
    s=one(s,'auto *steps=ar_speaker_steps(&n);','auto *steps=usingHP()?y700_hp_steps(&n):ar_speaker_steps(&n);')
    s=one(s,'acquiringHeldClock=!tdmClockHeld','acquiringHeldClock=!usingHP() && !tdmClockHeld')
    s=one(s,'releasingHeldClock=tdmClockHeld','releasingHeldClock=!usingHP() && tdmClockHeld')
    s=one(s,'auto *steps=ar_speaker_steps_held','auto *steps=usingHP()?y700_hp_steps(&n):ar_speaker_steps_held')
    s=one(s,'    amps.closed(seq);','    if(!usingHP()) amps.closed(seq);')
    s=s.replace('releasePlaybackHardware();','if(!usingHP()) releasePlaybackHardware();').replace('if(!tdmClockHeld) if(!usingHP())','if(!tdmClockHeld && !usingHP())')
    s=one(s,'bool spfAnnounced=false;', 'if(captureResources) y700_audio_register(changeRoute);\n    bool spfAnnounced=false;')
    s=one(s,'if(ready && output && !started && attemptedEpoch!=epoch && !beginGraph(epoch)) {','''const bool rxReady=erhaicapture::rxPower(usingHP() && (started || output) && ready);
        if(ready && output && !displayPaused() && !started && attemptedEpoch!=epoch &&
           ((!usingHP() || rxReady) ? !beginGraph(epoch) : erhaicapture::powerFailed())) {
            attemptedEpoch=epoch;''')
    s=one(s,'        publishReady(ready,ready && erhaicapture::usable());','''        const bool canStartHP=erhaicapture::rxPower(usingHP() && (started || output) && ready)
                              || erhaicapture::powerFailed();
        publishReady(ready,ready && erhaicapture::usable());''')
    s=one(s,'bool needStart=(available && requested', '''if(blocked && !started && !erhaicapture::active()) {
            drained=true; IOLockWakeup(lock,&drained,true);
        }
        bool needStart=(available && !displayPaused() && (!usingHP() || canStartHP) && requested''')
    s=one(s,'extern "C" const Sm8750PcmTransport *sm8750_pcm_dsp() {','''extern "C" bool y700_external_mic() {
    return y700audio::hasMic(__atomic_load_n(&currentJack,__ATOMIC_ACQUIRE));
}
extern "C" unsigned y700_get_jack() { return __atomic_load_n(&currentJack,__ATOMIC_ACQUIRE); }
extern "C" void y700_bind_route(RouteNotice fn) {
    IOLockLock(lock); routeNotice=fn; IOLockUnlock(lock);
}
extern "C" const Sm8750PcmTransport *sm8750_pcm_dsp() {''')
    s=one(s,'#include "Worker.inc"', '#include "Worker.inc"\n#include "DisplayAudio.inc"')
    s=one(s,'    attemptedEpoch=openedEpoch=epoch;', '''    attemptedEpoch=openedEpoch=epoch;
    if(!leftovers.uncertain && displayOutput()) return openDisplay(epoch);
    service->setProperty("PlaybackRoute",usingHP()?"USB-C Headphones":"Internal Speakers");''')
    # The original speaker pump duplicates LR into four slots. The stock
    # DPTX0 stream has exactly two channels, including silence and tail fill.
    s=one(s,'    auto *dst=static_cast<int16_t *>(pcmAt(slot*periodBytes));','''    const auto bytes=pump.period_bytes;
    auto *dst=static_cast<int16_t *>(pcmAt(slot*bytes));''')
    s=one(s,'bzero(dst,periodBytes);','bzero(dst,bytes);')
    s=one(s,'dmaClean(dst,periodBytes);','dmaClean(dst,bytes);')
    s=one(s,'*dst++=left; *dst++=right; *dst++=left; *dst++=right;',
          '*dst++=left; *dst++=right; if(!usingDp) { *dst++=left; *dst++=right; }')
    s=one(s,'(periodFrames-n)*8','(periodFrames-n)*(bytes/periodFrames)')
    s=one(s,'dmaClean(pcmAt(slot*periodBytes),periodBytes);','dmaClean(pcmAt(slot*bytes),bytes);')
    s=one(s,'pcmIova,plan.stream_id,&address','pcmIova,usingDp?0x1001:plan.stream_id,&address')
    s=one(s,'slots,periodBytes,depth,500','slots,usingDp?y700dpa::periodBytes:periodBytes,depth,500')
    s=one(s,'            if(!usingHP()) releasePlaybackHardware();',
          '            if(!usingHP() && !displayOutput()) releasePlaybackHardware();')
    s=one(s,'    if(cleaning) {','''    if(usingDp) {
        // Like the speaker, rebuild a failed running graph for the same HAL open.
        if(readyNotified && seq.error) attemptedEpoch=~0u;
        const bool failed=!readyNotified && openedEpoch==currentEpoch;
        started=priming=readyNotified=false;
        releaseDisplay();
        if(failed) notifyStopped();
        return;
    }
    if(cleaning) {''')
    s=one(s,'    if(!cleaning && seq.state==ArSeqUp && !output', '''    if(usingDp) {
        if(seq.dsp_down) {
            dpUncertain=false;
            setStreaming(false);
            closeGraph(currentEpoch);
            return;
        }
        if(seq.undo_errors || (seq.timeouts && seq.pending_opcode==AR_OP_MEM_MAP))
            dpUncertain=true;
        if(dpUncertain) return; // keep the PCM mapping pinned until DSP loss
        if(!output && seq.state==ArSeqIdle) ar_seq_abort(&seq,ArSeqErrAbort,0);
    }
    if(!cleaning && seq.state==ArSeqUp && !output''')
    s=one(s,'answer.dst_port==seq.pending_port) ar_seq_receive(&seq,m.bytes,m.size);',
          '''answer.dst_port==seq.pending_port) {
        const bool mapping=usingDp && seq.pending_opcode==AR_OP_MEM_MAP;
        ar_seq_receive(&seq,m.bytes,m.size);
        if(mapping && seq.error==ArSeqErrAnswer) dpUncertain=true;
    }''')
    s=one(s,'extern "C" bool y700_external_mic() {','''extern "C" bool y700_dp_sound(unsigned action) {
    return offerDisplay(action);
}
extern "C" bool y700_get_dp_sound() {
    return __atomic_load_n(&dpOffer,__ATOMIC_ACQUIRE);
}
extern "C" bool y700_external_mic() {''')
    (out/'ErhaiAudio.cpp').write_text('''#include "Route.h"
#include "Graph.cpp"
namespace erhai { void invalidateCodec(); int headphonesOn(void *); int headphonesOff(void *); }
namespace erhaicapture { bool rxPower(bool); bool powerFailed(); }
'''+s)

def frontend(out):
    h=(src/'AudioDataSource.h').read_text()
    h=one(h,'const uint32_t source = input ? 0x696d6963U : 0x6973706bU;', 'const uint32_t source = routeSource(input);')
    h=one(h,'input ? "Internal Microphone" : "Internal Speakers"', 'routeLabel(input)')
    (out/'AudioDataSource.h').write_text(h)
    s=(src/'Sm8750AudioDevice.cpp').read_text()
    s=one(s,'#include "AudioDataSource.h"', '''#include "Route.h"
#include <IOKit/IOMessage.h>
extern "C" unsigned y700_get_jack();
extern "C" bool y700_get_dp_sound();
extern "C" void y700_bind_route(void (*)(unsigned));
static bool plugged(bool input) {
    unsigned j=y700_get_jack();
    return input?y700audio::hasMic(j):j!=0;
}
static uint32_t routeSource(bool input) {
    if(plugged(input)) return input?0x656d6963U:0x6864706eU;
    if(!input && y700_get_dp_sound()) return 0x64706f75U;
    return input?0x696d6963U:0x6973706bU;
}
static const char *routeLabel(bool input) {
    if(plugged(input)) return input?"USB-C Headset Microphone":"USB-C Headphones";
    if(!input && y700_get_dp_sound()) return "DisplayPort Audio";
    return input?"Internal Microphone":"Internal Speakers";
}
#include "AudioDataSource.h"''')
    s=one(s,'e->setProperty("device name", uid);','e->setProperty("device name", routeLabel(isInput));')
    s=one(s,'"OnePlus"','"Lenovo"')
    s=one(s,'isInput ? TerminalMicrophone : TerminalSpeaker','isInput ? (plugged(true)?0x686d6963u:TerminalMicrophone) : (plugged(false)?0x68647068u:TerminalSpeaker)')
    s=one(s,'    if (starting && !startCancel) {','''    if (running && !starting) {
        // A jack change reopens the DSP graph while HAL still owns the ring.
        // Realign its old sample cursor to the first new hardware timestamp.
        const auto &tp=timingProfile(timingMode);
        anchorSample=(pacedDone/tp.zeroTimePeriod)*tp.zeroTimePeriod;
        anchorHost=anchorHostTime-absolute(pacedDone-anchorSample);
        wrapHasSample=false; wrapMinOffset=0;
        auto *e=status();
        e->hostTime=anchorHost;
        __asm__ volatile("dmb ish" ::: "memory");
        e->sampleTime=anchorSample;
        __asm__ volatile("dmb ish" ::: "memory");
        e->seed=++seed;
    }
    if (starting && !startCancel) {''')
    s=one(s,'static bool publishDevice(','''static Sm8750AudioDevice *routeDevices[2];
static void republish(unsigned) {
    for(auto &slot:routeDevices) {
        auto *d=__atomic_load_n(&slot,__ATOMIC_ACQUIRE);
        if(!d) continue;
        d->publish(d);
        if(OSIterator *it=d->getClientIterator()) {
            while(auto *object=it->getNextObject()) {
                auto *c=OSDynamicCast(Sm8750AudioUserClient,object);
                if(!c) continue;
                d->publish(c);
                IOLockLock(gTransportLock);
                c->sendControlNotification(ControlDataSource,routeSource(d->isInput));
                IOLockUnlock(gTransportLock);
            }
            it->release();
        }
        d->messageClients(kIOMessageServicePropertyChange);
    }
}
static bool publishDevice(''')
    s=one(s,'    if (!ok && device)', '''    if(ok) {
        __atomic_store_n(&routeDevices[input?1:0],device,__ATOMIC_RELEASE);
        y700_bind_route(republish);
        device->publish(device);
    }
    if (!ok && device)''')
    s=one(s,'    if (type != 0) return kIOReturnBadArgument;', '    if (type != 0) return kIOReturnBadArgument;\n    IOLockLock(gTransportLock);')
    s=one(s,'if (old != MACH_PORT_NULL) IOUserClient::releaseNotificationPort(old);\n    }','if (old != MACH_PORT_NULL) IOUserClient::releaseNotificationPort(old);\n    }\n    IOLockUnlock(gTransportLock);')
    (out/'Sm8750AudioDevice.cpp').write_text(s)

def build(out):
    dp=here.parent/'y700_usb3/dp_audio'
    subprocess.run([sys.executable,'-B',dp/'stock_dp.py','--out',out/'DpGraph.inc'],check=True)
    graphs(out); codec(out); pipeline(out); worker(out); frontend(out)
    k=Path(subprocess.check_output(['xcrun','--show-sdk-path'],text=True).strip())/'System/Library/Frameworks/Kernel.framework/Headers'
    flags=['-target','arm64e-apple-macosx26.0','-mkernel','-O2','-ffreestanding','-ffixed-x18','-mno-red-zone',
           '-fno-jump-tables','-fstack-protector-strong','-Wall','-Wextra','-Werror','-Wno-sign-conversion',
           '-Wno-unused-parameter','-Wno-implicit-int-conversion','-Wno-shorten-64-to-32','-Wno-missing-field-initializers',
           '-I',out,'-I',here,'-I',dp,'-I',drivers/'common/include','-I',drivers/'common/log','-I',audio,'-I',mic,'-I',src,
           '-I',drivers/'soc/power/Sm8750Power']
    for file in sorted(out.glob('*.c*')):
        cpp=file.suffix=='.cpp'
        extra=['-std=c++20','-fno-exceptions','-fno-rtti','-DKERNEL','-DSM8750_KEXT_NAME="Audio"','-DKERNEL_EXTENSION','-DIOLOCKS_INLINE',
               '-D__lck_mtx_t__=lck_mtx_t','-nostdinc++','-isystem',k,'-include',here/'sdk.h'] if cpp else ['-std=c11']
        subprocess.run(['/usr/bin/clang++' if cpp else '/usr/bin/clang',*flags,*extra,'-c',file,'-o',file.with_suffix('.o')],check=True)

def apply(native):
    with tempfile.TemporaryDirectory() as d:
        out=Path(d)
        build(out)
        jobs=[]
        for obj in sorted(out.glob('*.o')):
            dst=native/('ErhaiAudioOutput' if obj.stem=='Sm8750AudioDevice' else 'ErhaiAudio')/obj.name
            if not dst.is_file(): raise ValueError(dst)
            jobs.append((obj,dst))
        for obj,dst in jobs: shutil.copyfile(obj,dst)
        print('PASS: Y700 audio overlay', len(jobs), 'arm64e objects')

if __name__=='__main__':
    apply(Path(sys.argv[1]).resolve())
