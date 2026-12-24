// SPDX-License-Identifier: BSD-2-Clause-Patent
// Y700 long edge only. UCSI connector 1 and xHCI port 2 use different numbering.
// Never reuse an old orientation after detach, a new USB role or generation.
#pragma once
#include "Y700UsbSession.h"
namespace y700 {
struct Route {
    uint32_t bootGeneration=0, lastSequence=0, detaches=0;
    uint64_t epoch=0, updated=0, expires=0, notified=0;
    bool attached=false, permit=false, counted=false;
    PortWitnesses witnesses{};
    void invalidate() {
        attached=permit=false;
        // Keep the publication high-water mark across role loss or detach.
        expires=notified=0;
        witnesses={};
    }
    bool status(const Sm8750UsbcObservation &o, uint64_t now, unsigned selected,
                const uint32_t *presence=nullptr) {
        // A disconnect/reconnect can fit between two identical UCSI polls.
        if (presence) {
            const auto n=erhaipower::UsbcPresence::detaches(*presence);
            if (counted && detaches!=n) invalidate();
            counted=true;
            detaches=n;
            if ((*presence&3u)!=erhaipower::UsbcPresence::kPartner) {
                invalidate(); return false;
            }
        } else if (counted) { invalidate(); return false; }
        if (selected!=1 || o.connector!=1 || !sm8750_usbc_observation_fresh(&o,now) ||
            !o.generation || (bootGeneration && (int32_t(o.generation-bootGeneration)<0 ||
             int32_t(o.seq-lastSequence)<0 || o.updated_ms<updated ||
             (o.seq==lastSequence && (!attached || o.updated_ms!=updated ||
              o.expires_ms!=expires || o.generation!=bootGeneration))))) {
            invalidate(); return false;
        }
        if (bootGeneration!=o.generation || o.updated_ms>expires) invalidate();
        const auto previous=witnesses.ucsi;
        observePort(witnesses,o,now);
        auto &u=witnesses.ucsi;
        bootGeneration=o.generation;
        lastSequence=o.seq;
        updated=o.updated_ms;
        expires=o.expires_ms;
        if (!u.connected || !(u.partnerFlags&sm8750ucsi::kPartnerFlagUsb) ||
            !hostGate(true,portView(witnesses))) {
            invalidate(); return false;
        }
        // A role change or replacement partner must not inherit an old mux.
        if (attached && (previous.partnerType!=u.partnerType || previous.orientation!=u.orientation)) {
            attached=permit=witnesses.panSeen=false;
            notified=0;
        }
        if (!attached) {
            ++epoch;
            attached=true;
        }
        return true;
    }
    // The caller must tag at arrival and supply a verified board port mapping.
    bool event(const sm8750ucsi::PortNotification &p, uint64_t capturedEpoch,
               unsigned mapped, uint64_t now) {
        if (!attached || epoch!=capturedEpoch) return false;
        if (now<updated || now<notified || now>expires || mapped>1) { invalidate(); return false; }
        if (p.port!=mapped) {
            if (p.svid || p.dp || p.mux==sm8750ucsi::kMuxDp4 || p.mux==sm8750ucsi::kMuxUsb3Dp)
                invalidate();
            return false;
        }
        if (!p.ok || !p.full || p.mux!=sm8750ucsi::kMuxUsb3 || p.svid || p.dp || p.orientation>1 ||
            (permit && (p.orientation!=witnesses.pan.orientation || p.port!=witnesses.pan.port))) {
            // Retire even queued USB-only messages from before a DP transition.
            invalidate();
            return false;
        }
        notified=now;
        witnesses.pan=p;
        witnesses.panSeen=permit=true;
        return true;
    }
    bool session(Session &s, uint64_t now, unsigned selected, bool halted,
                 bool exclusive, unsigned gpioCC) const {
        s={};
        if (!attached || now<updated || now<notified || now>expires || !permit || selected!=1 || !halted ||
            !exclusive || gpioCC<1 || gpioCC>2) return false;
        auto w=witnesses;
        w.gpioRead=true;
        w.gpioHigh=gpioCC==2;
        auto v=portView(w);
        s={1,selected,1,gpioCC,epoch,exclusive,halted,true,v,w.pan.port};
        if (w.pan.mux==sm8750ucsi::kMuxUsb3Dp) s.sharedPin=w.pan.dp&63;
        return eligible(s);
    }
};
}
