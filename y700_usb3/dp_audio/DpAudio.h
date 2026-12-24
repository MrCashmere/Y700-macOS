// SPDX-License-Identifier: GPL-2.0-only
// Standalone, serialized worker. All DSP submissions are explicit; no device
// registration, interrupts, routing, speaker control or video callbacks.
#pragma once
#include "Display.h"
#include "Graph.h"
#include "AudioPcm.h"
#include "OutputVolume.h"

namespace y700dpa {
enum class Phase : uint8_t { idle, opening, priming, playing, stopping, blocked };
enum class Error : uint8_t { none, detached, link, dsp, timeout, dma, cleanup };

template<class Owner> class Endpoint {
    Owner &owner;
    Display<Owner> display;
    Graph graph{};
    ArPump pump{};
    Link link{};
    Buffer buffer{};
    Sm8750OutputSink sink{};
    Phase phase=Phase::idle;
    Error error=Error::none;
    uint32_t serial=0;
    uint64_t last=0, sent=0;
    bool on=false, uncertain=false;
    int gain=0;

    bool alive() const {
        return phase==Phase::opening || phase==Phase::priming || phase==Phase::playing;
    }
    void end(Error why) {
        if (phase==Phase::idle) return;
        if (error==Error::none) error=why;
        if (alive()) phase=Phase::stopping;
    }
    void release() {
        if (uncertain || !display.restore(link) || !owner.unpin(link)) {
            if (error==Error::none) error=Error::cleanup;
            phase=Phase::blocked;
            return;
        }
        auto cb=sink;
        sink={}; buffer={}; link={}; on=false;
        phase=Phase::idle;
        if (cb.stopped) cb.stopped(cb.context,error!=Error::none);
    }
    unsigned pcm(Packet &out,uint64_t ms,uint64_t ticks) {
        if (ar_pump_check(&pump,uint32_t(ms))) {
            end(Error::timeout);
            return 0;
        }
        const int slot=ar_pump_free_slot(&pump);
        if (slot<0) return 0;
        auto dst=buffer.cpu+unsigned(slot)*frames*channels;
        // Prime with silence until the first four completions establish
        // the hardware clock. Never duplicate stereo to speaker slots.
        unsigned n=phase==Phase::playing ? sink.pull(sink.context,dst,frames,ticks) : 0;
        if (n>frames) { end(Error::dma); return 0; }
        for (unsigned i=0;i<n*channels;++i)
            dst[i]=int16_t((int32_t(dst[i])*gain)/ERHAI_OUTPUT_VOLUME_Q15_ONE);
        for (unsigned i=n*channels;i<frames*channels;++i) dst[i]=0;
        if (!owner.clean(dst,periodBytes)) { end(Error::dma); return 0; }
        if (!owner.current(link)) { end(Error::detached); return 0; }
        const auto bytes=ar_pump_write(&pump,out.data,sizeof(out.data),uint32_t(ms));
        if (!bytes) end(Error::dma);
        return bytes;
    }
public:
    explicit Endpoint(Owner &o):owner(o),display(o) {}
    Endpoint(const Endpoint &)=delete;
    Endpoint &operator=(const Endpoint &)=delete;
    Phase state() const { return phase; }
    Error failure() const { return error; }
    bool needsDspRecovery() const { return uncertain; }
    void volume(int percent,bool muted) { gain=muted ? 0 : erhai_output_volume_q15(percent); }

    // The owner atomically lends an already active SST link and the single
    // playback path. All resources remain pinned until unpin succeeds.
    bool start(const Link &l,const uint8_t *edid,size_t bytes,Buffer region,
               Sm8750OutputSink source,int percent,bool muted) {
        if (phase!=Phase::idle || !l.valid() || !acceptsStereo(edid,bytes) ||
            !source.pull || serial>=0x1fffff ||
            !graph.init(region,0x40000000u+((serial+1)<<9)) || !owner.tryPin(l,region))
            return false;
        ++serial;
        link=l; buffer=region; on=uncertain=false;
        error=Error::none; last=sent=0;
        phase=Phase::opening;
        if (!display.available(link)) {
            end(Error::link);
            ar_seq_abort(&graph.seq,ArSeqErrAbort,0);
            release();
            return false;
        }
        sink=source;
        volume(percent,muted);
        return true;
    }
    void stop() { end(Error::none); }

    // Call repeatedly until zero, and again on events, replies or timer.
    // ms is monotonic milliseconds. ticks is the HAL host time.
    unsigned next(Packet &out,uint64_t ms,uint64_t ticks) {
        if (phase==Phase::idle) return 0;
        auto &s=graph.seq;
        if (ms<last) end(Error::timeout);
        else last=ms;
        if (alive() && !owner.current(link)) end(Error::detached);
        if (alive() && !(on ? display.streaming(link) : display.videoReady(link))) end(Error::link);
        if (s.state==ArSeqWaiting && last-sent>=5000) {
            if (s.pending_opcode==AR_OP_MEM_MAP) uncertain=true;
            ar_seq_timeout(&s);
            end(Error::timeout);
        }
        if (alive() && graph.aboutToStartDevice()) {
            on=display.start(link);
            if (!on) end(Error::link);
        }
        if (!alive()) {
            // Clearing output never waits for delayed ADSP acknowledgements.
            // Even a partial register transaction has a cleanup journal.
            if (display.restore(link)) on=false;
            if (s.undo_errors) {
                // Do not unmap memory behind an unconfirmed graph stop.
                uncertain=true;
                phase=Phase::blocked;
                return 0;
            }
            if (s.state==ArSeqWaiting) return 0;
            if (s.state==ArSeqUp) ar_seq_stop(&s);
            if (s.state==ArSeqIdle) ar_seq_abort(&s,ArSeqErrAbort,0);
        }
        const auto n=ar_seq_next(&s,out.data,sizeof(out.data));
        if (n) { sent=last; return n; }
        if (s.state==ArSeqWaiting) return 0;
        if (s.state==ArSeqFailed || s.state==ArSeqDown) {
            if (s.state==ArSeqFailed && s.error!=ArSeqErrAbort) end(Error::dsp);
            release();
            return 0;
        }
        if (s.state!=ArSeqUp || !alive()) return 0;
        if (phase==Phase::opening) {
            if (ar_pump_init(&pump,graph.address,s.handle,AR_PORT_DATA,slots,periodBytes,depth,500)) {
                end(Error::dma);
                return 0;
            }
            pump.token_base=0x80000000u+(serial<<4);
            phase=Phase::priming;
        }
        return pcm(out,last,ticks);
    }
    // A send failure is ambiguous. A missing command response still has
    // to expire or arrive; the buffer stays mapped until confirmed stop.
    void sendFailed() { end(Error::dsp); }

    bool receive(const uint8_t *in,unsigned n,uint64_t ticks) {
        if (!in || n>GPR_MAX_PACKET || phase==Phase::idle) return false;
        ArAnswer a{};
        const int kind=ar_parse(in,n,&a);
        if (kind<=0 || a.src_domain!=GPR_DOMAIN_ADSP || a.dst_domain!=GPR_DOMAIN_APPS)
            return false;
        auto &s=graph.seq;
        if (s.state==ArSeqWaiting && a.dst_port==s.pending_port && a.token==s.pending_token &&
            (a.src_port==AR_APM_IID || (a.src_port==AR_IID_PLAY_SHMEM && s.pending_opcode==AR_OP_SET_CFG))) {
            const bool mapping=s.pending_opcode==AR_OP_MEM_MAP;
            const int rc=ar_seq_receive(&s,in,n);
            if (rc==ArSeqError) {
                if (mapping && s.error==ArSeqErrAnswer) uncertain=true;
                end(Error::dsp);
            }
            return rc!=ArSeqIgnored;
        }
        if ((phase!=Phase::playing && phase!=Phase::priming) || kind!=ArWriteDone ||
            a.src_port!=AR_IID_PLAY_SHMEM || a.dst_port!=AR_PORT_DATA ||
            a.token-pump.token_base>=slots) return false;
        if (!owner.current(link)) { end(Error::detached); return false; }
        if (ar_pump_done(&pump,&a)<0) { end(Error::dma); return true; }
        if (phase==Phase::priming && pump.returned>=depth) {
            phase=Phase::playing;
            if (sink.ready) sink.ready(sink.context,ticks);
        }
        return true;
    }
    // No DSP reset is requested here. Only the platform can confirm a
    // completed restart that has invalidated all previous DMA mappings.
    bool recovered() {
        if (phase!=Phase::blocked || !uncertain || !owner.dspGone(link)) return false;
        uncertain=false;
        graph.seq.undo_errors=0;
        graph.seq.state=ArSeqDown;
        release();
        return phase==Phase::idle;
    }
};
} // namespace y700dpa
