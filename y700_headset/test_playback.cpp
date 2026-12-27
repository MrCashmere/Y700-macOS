// SPDX-License-Identifier: BSD-2-Clause-Patent
// Single-threaded replay of the Y700 overlay. The DSP is a queue of wire packets.
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include "Route.h"
#include "AudioPcm.h"
#include "AudioRecovery.h"
#include "OutputVolume.h"
#include "Stream.inc"

using IOLock = bool;
IOLock mutex;
void IOLockLock(IOLock *p) { assert(p && !*p); *p=true; }
void IOLockUnlock(IOLock *p) { assert(*p); *p=false; }
void IOLockWakeup(IOLock *p,void *,bool) { assert(*p); }
enum { kMillisecondScale, THREAD_UNINT, THREAD_TIMED_OUT, kIOMessageServicePropertyChange };
void clock_interval_to_deadline(unsigned ms,int,uint64_t *out) { *out=ms; }
int IOLockSleepDeadline(IOLock *,bool *,uint64_t,int);
struct IOService {
    template<class... A> void setProperty(A...) {}
    void registerService() {}
    void messageClients(int) {}
} device;
constexpr bool kOSBooleanTrue=true, kOSBooleanFalse=false;
void IOLog(const char *,...) {}
namespace erhai_log { void logf(const char *,...) {} }
namespace sm8750power { bool llccIslandReady() { return true; } }
struct Sm8750AdspChannel {};
struct Sm8750AdspHealth { unsigned fatal_reports, fatal; };
void sm8750_adsp_health(Sm8750AdspHealth *) {}
void erhai_adsp_irq_counters(uint64_t *,uint64_t *,uint64_t *) {}
uint64_t ms=100;
uint64_t mach_absolute_time() { return ms; }
uint64_t nowMs() { return ms; }
uint64_t nowNs() { return ms*1000000; }

namespace erhai {
constexpr unsigned pcmIova=y700dpa::pcmIova, pcmDirectionBytes=y700dpa::playbackBytes;
int16_t pcm[pcmDirectionBytes/sizeof(int16_t)];
void *pcmAt(unsigned offset) { assert(offset<sizeof pcm); return pcm+offset/2; }
void dmaClean(void *p,unsigned bytes) {
    auto *at=static_cast<int16_t *>(p);
    assert(at>=pcm && size_t(at-pcm)*sizeof *at+bytes<=sizeof pcm);
}
bool preparePcmWindow() { return true; }
bool ampsProbe() { return true; }
void invalidateCodec() {}
// No DP event (including a silent retime) may start a speaker or a codec job.
bool preparePlaybackHardware() { std::abort(); }
void releasePlaybackHardware() { std::abort(); }
int ampsOn(void *) { std::abort(); }
int ampsOff(void *) { std::abort(); }
int headphonesOn(void *) { std::abort(); }
int headphonesOff(void *) { std::abort(); }
int runHardwareAction(int (*)(void *),void *) { std::abort(); }
const ArStep *y700_hp_steps(unsigned *) { std::abort(); }
}
namespace erhaicapture {
bool recording, pending, allowed;
void requestLocked(bool input) { assert(mutex); recording=input; }
void controlLocked(int,int) {}
unsigned popLocked(int16_t *,unsigned) { return 0; }
bool commandPending() { return pending; }
bool active() { return pending; }
bool needsStartLocked() { return false; }
bool powerFailed() { return false; }
bool rxPower(bool) { return false; }
bool usable() { return true; }
void disconnect(bool) {}
void reconnect() {}
void advance(uint64_t,bool grant) { allowed=grant; }
void packet(const uint8_t *,unsigned,const ArAnswer &,int) {}
}

struct Command { uint32_t op,token,from,to,words[10]; };
std::deque<Command> wire;
int sm8750_adsp_send(Sm8750AdspChannel *,const uint8_t *bytes,unsigned size) {
    GprPacket p{};
    assert(!mutex && gpr_decode(bytes,size,&p)==GprOk);
    Command q{p.opcode,p.token,p.src_port,p.dst_port,{}};
    memcpy(q.words,p.payload,std::min<size_t>(sizeof q.words,p.payload_bytes));
    if (q.op==AR_OP_WRITE) {
        assert(q.from==AR_PORT_DATA && q.to==AR_IID_PLAY_SHMEM && q.words[3]==1920);
        assert(q.words[0]>=erhai::pcmIova && q.words[0]-erhai::pcmIova<=32768-1920);
    } else {
        assert(wire.empty() && !erhaicapture::pending);
        if (q.op==AR_OP_MEM_MAP) assert(q.words[2]==erhai::pcmIova && q.words[4]==32768);
        if (q.op==AR_OP_MEM_UNMAP) assert(q.words[0]==77);
    }
    wire.push_back(q);
    return 0;
}
#include "Playback.inc"

int IOLockSleepDeadline(IOLock *p,bool *done,uint64_t,int) {
    assert(!started && !erhaicapture::recording);
    IOLockUnlock(p); turn(); IOLockLock(p);
    assert(*done);
    return 0;
}
unsigned notices, anchors, stops, pulls;
uint32_t pulled=1;
uint32_t pull(void *,int16_t *out,uint32_t frames,uint64_t) {
    assert(!mutex && frames==480 && pulled<=frames);
    ++pulls;
    for (unsigned i=0;i<pulled;i++) { out[2*i]=32767; out[2*i+1]=-32767; }
    return pulled;
}
Command take(uint32_t op,uint32_t graph=0) {
    assert(!wire.empty() && wire.front().op==op);
    const auto q=wire.front();
    if (graph) assert(q.words[9]==graph);
    wire.pop_front();
    return q;
}
bool reply(const Command &q,unsigned status=0) {
    GprPacket r{};
    r.src_domain=GPR_DOMAIN_ADSP; r.dst_domain=GPR_DOMAIN_APPS;
    r.src_port=q.to; r.dst_port=q.from; r.token=q.token;
    r.opcode=GPR_OP_BASIC_RESULT;
    uint32_t data[]={q.op,status,0,0};
    unsigned bytes=8;
    if (q.op==GPR_OP_APM_GET_SPF_STATE) { r.opcode=GPR_OP_APM_SPF_STATE; data[0]=1; bytes=4; }
    if (q.op==AR_OP_MEM_MAP && !status) { r.opcode=AR_OP_MEM_MAP_DONE; data[0]=77; bytes=4; }
    if (q.op==AR_OP_WRITE) {
        r.opcode=AR_OP_WRITE_DONE; bytes=16;
        memcpy(data,q.words,12); data[3]=status;
    }
    uint8_t b[GPR_MAX_PACKET];
    const unsigned n=gpr_encode(b,sizeof b,&r,data,bytes);
    assert(n);
    ms+=periodTicks;
    receive(nullptr,b,n);
    return turn();
}
void online() {
    linkState(nullptr,1); turn();
    assert(!started);
    reply(take(GPR_OP_APM_GET_SPF_STATE));
}
void openStream() {
    assert(dpClaim && usingDp && !erhaicapture::allowed);
    reply(take(AR_OP_GRAPH_OPEN,AR_SG_PLAY));
    for (unsigned i=0;i<3;i++) reply(take(AR_OP_SET_CFG));
}
void startStream() {
    openStream();
    reply(take(AR_OP_MEM_MAP));
    for (auto op:{AR_OP_GRAPH_PREPARE,AR_OP_GRAPH_START}) {
        reply(take(op,y700dpa::deviceGraph));
        reply(take(op,AR_SG_PLAY));
    }
    assert(wire.size()==4 && priming && pump.in_flight==4 && erhaicapture::allowed);
}
void prime() {
    startStream();
    const auto before=anchors;
    for (unsigned i=0;i<4;i++) {
        assert(anchors==before);
        reply(take(AR_OP_WRITE));
    }
    assert(anchors==before+1 && readyNotified && !priming);
}
bool unwind() {
    for (auto graph:{AR_SG_PLAY,y700dpa::deviceGraph}) {
        assert(dpClaim);
        reply(take(AR_OP_GRAPH_STOP,graph));
    }
    assert(dpClaim);
    reply(take(AR_OP_MEM_UNMAP));
    assert(dpClaim);
    return reply(take(AR_OP_GRAPH_CLOSE,AR_SG_PLAY));
}

void check(bool ok,const char *message) {
    if (!ok) { fprintf(stderr,"FAIL %s\n",message); std::exit(1); }
}
void routes() {
    using namespace erhai;
    assert(routeSource(false)==0x6973706b && !strcmp(routeLabel(false),"Internal Speakers"));
    speakerPlan();
    pump.period_bytes=periodBytes;
    control(nullptr,50,0); fill(0,true,0);
    assert(pcm[0]==1036 && pcm[1]==-1036 && pcm[2]==1036 && pcm[3]==-1036 && !pcm[4]);
    running(nullptr,1,1);
    assert(changeRoute(1,0,0) && changeRoute(0,2,y700audio::Mic1));
    assert(y700_external_mic() && routeSource(true)==0x656d6963 && erhaicapture::recording);
    const auto epoch=playbackEpoch;
    assert(y700_dp_sound(1) && y700_dp_sound(2) && y700_dp_sound(0) && y700_dp_sound(1));
    assert(!displayOutput() && !displayPaused() && playbackEpoch==epoch);
    assert(routeSource(false)==0x6864706e && !strcmp(routeLabel(false),"USB-C Headphones"));
    check(notices==1,"masked DP hotplug republished the active headset");
    speakerPlan();
    pump.period_bytes=periodBytes;
    control(nullptr,101,0);
    pulled=0; fill(0,true,0);
    assert(!hpRamp && !pcm[0]);
    pulled=480;
    for (unsigned pass=0;pass<2;pass++) {
        fill(0,true,0);
        for (unsigned i=0;i<480;i++) {
            const int gain=8191*int(pass*480+i+1)/960;
            assert(pcm[4*i]==gain && pcm[4*i+1]==-gain && pcm[4*i+2]==gain && pcm[4*i+3]==-gain);
        }
    }
    pulled=1;
    control(nullptr,50,0); fill(0,true,0);
    assert(pcm[0]==259 && pcm[1]==-259 && pcm[2]==259 && pcm[3]==-259 && !pcm[4]);
    assert(changeRoute(1,0,0) && changeRoute(0,0,0));
    assert(notices==2 && erhaicapture::recording && !y700_external_mic());
    assert(displayOutput() && routeSource(false)==0x64706f75 && !strcmp(routeLabel(false),"DisplayPort Audio"));
    assert(routeSource(true)==0x696d6963 && !strcmp(routeLabel(true),"Internal Microphone"));
    turn(); prime();
    reply(take(AR_OP_WRITE));
    const auto *stereo=static_cast<int16_t *>(pcmAt(wire.back().words[0]-pcmIova));
    assert(stereo[0]==1036 && stereo[1]==-1036 && !stereo[2]);
    control(nullptr,-1,1); fill(0,true,0);
    assert(!pcm[0] && !pcm[1]);
    control(nullptr,100,0); fill(0,true,0);
    assert(pcm[0]==32767 && pcm[1]==-32767 && !pcm[2]);
    control(nullptr,0,0); fill(0,true,0);
    assert(!pcm[0] && !pcm[1]);
}
// The final completion from the old plug would establish a false HAL anchor.
void replug() {
    startStream();
    for (unsigned i=0;i<3;i++) reply(take(AR_OP_WRITE));
    const auto stale=wire.front();
    assert(!y700_dp_sound(0) && notices==2);
    for (unsigned i=0;i<4;i++) reply(take(AR_OP_WRITE));
    assert(!anchors && unwind() && !stops && !dpClaim);
    assert(y700_dp_sound(0) && y700_dp_sound(1) && notices==3);
    turn(); startStream();
    for (unsigned i=0;i<3;i++) reply(take(AR_OP_WRITE));
    reply(stale);
    assert(!anchors && pump.returned==3 && wire.size()==4);
    reply(take(AR_OP_WRITE));
    assert(anchors==1 && readyNotified && !pulls);
}
void pinnedUntilLost() {
    assert(dpUncertain && dpClaim && !y700_dp_sound(0));
    assert(!turn() && wire.empty() && !y700_dp_sound(0));
    linkState(nullptr,0); turn();
    assert(!dpUncertain && !dpClaim && y700_dp_sound(0));
}
void replay(const char *name) {
    if (!strcmp(name,"route")) return routes();
    assert(y700_dp_sound(1) && y700_dp_sound(1) && notices==1);
    running(nullptr,1,1);
    erhaicapture::pending=true; turn();
    assert(wire.empty() && dpClaim);
    erhaicapture::pending=false; turn();
    if (!strcmp(name,"replug")) return replug();
    if (!strcmp(name,"refused")) {
        reply(take(AR_OP_GRAPH_OPEN),1);
        assert(!started && !dpClaim && stops==1 && !anchors);
        assert(!turn() && wire.empty());
        running(nullptr,0,1); running(nullptr,1,1); turn();
        return prime();
    }
    if (!strcmp(name,"map")) {
        openStream();
        const auto late=take(AR_OP_MEM_MAP);
        ms=commandDeadline; turn(); reply(late);
        return pinnedUntilLost();
    }
    prime();
    const auto old=wire.front();
    const auto epoch=playbackEpoch;
    if (!strcmp(name,"retime") || !strcmp(name,"undo")) {
        assert(!y700_dp_sound(2) && displayPaused() && notices==1);
        for (unsigned i=0;i<4;i++) {
            assert(!y700_dp_sound(2));
            reply(take(AR_OP_WRITE));
        }
        if (!strcmp(name,"undo")) {
            reply(take(AR_OP_GRAPH_STOP),1);
            return pinnedUntilLost();
        }
        assert(!unwind() && y700_dp_sound(2) && !dpClaim);
        assert(!turn() && wire.empty() && playbackEpoch==epoch+1);
        assert(y700_dp_sound(1) && notices==1);
        turn(); prime();
        assert(anchors==2 && playbackEpoch==epoch+2);
        return;
    }
    if (!strcmp(name,"lost")) {
        wire.clear(); // the old DSP instance is gone
        linkState(nullptr,0); turn();
        assert(!dpClaim && !started && wire.empty());
        online();
        check(dpClaim && started,"DSP came back but the running DP request stayed silent");
    } else {
        const auto bad=take(AR_OP_WRITE);
        const auto late=wire;
        wire.clear();
        reply(bad,1);
        for (const auto &q:late) reply(q);
        if (!strcmp(name,"timeout")) {
            const auto stop=take(AR_OP_GRAPH_STOP);
            ms=commandDeadline; turn(); reply(stop);
            return pinnedUntilLost();
        }
        assert(!strcmp(name,"period"));
        check(unwind(),"confirmed DP unwind did not wake the same running request");
        turn();
    }
    prime();
    assert(anchors==2 && playbackEpoch==epoch && erhaicapture::recording);
    auto foreign=wire.front();
    ++foreign.from;
    reply(foreign); reply(old);
    assert(wire.size()==4 && pump.in_flight==4 && pump.returned==4 && !pulls);
    reply(take(AR_OP_WRITE));
    assert(pulls==1 && anchors==2);
}
int main(int argc,char **argv) {
    assert(argc==2);
    lock=&mutex;
    service=&device;
    periodTicks=10;
    const Sm8750OutputSink sink{nullptr,[](void *,uint64_t) { assert(!mutex); ++anchors; },
                                [](void *,int) { assert(!mutex); ++stops; },pull};
    bindOutput(nullptr,&sink);
    y700_bind_route([](unsigned){ assert(!mutex); ++notices; });
    online();
    replay(argv[1]);
    assert(!mutex);
    printf("PASS Y700 DP playback %s\n",argv[1]);
}
