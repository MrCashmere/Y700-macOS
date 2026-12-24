// SPDX-License-Identifier: BSD-2-Clause-Patent
// Nonblocking read-only sampling during a live host loan. No port resets.
// xHCI Supported Protocol / PSI fields: Linux drivers/usb/host/xhci-ext-caps.h.
#pragma once
#include "Y700WarmPhy.h"

namespace y700 {
enum class Rate : uint8_t { unknown, gen1, gen2 };
struct SpeedTable {
    uint8_t port=0;
    bool checkLanes=false;
    Rate speed[16]={};
    // Y700 exposes one SS root port. Reject ambiguous protocol ranges,
    // truncated tables, asymmetric or multi-lane encodings.
    template<class Bus> bool discover(Bus &bus,const Xhci &x) {
        *this={};
        if (!x.sane || x.xecp>=kXhciBytes/4 || !capsSane(x)) return false;
        uint32_t at=4*x.xecp;
        uint32_t occupied=0;
        SpeedTable candidate{};
        for(unsigned i=0;i<kXcapMax;++i) {
            if(at<x.capLength || at>kXhciBytes-4) return false;
            uint32_t h=bus.rd(kXhci+at), next=(h>>8)&255u;
            if(!h || h==0xffffffffu || (next && at+4*next>kXhciBytes-4))return false;
            if((h&255)==kXcapProtocol) {
                if(at>kXhciBytes-16 || (next && next<4))return false;
                uint32_t ports=bus.rd(kXhci+at+8);
                unsigned count=ports>>28, first=ports&255, n=(ports>>8)&255;
                if(!first || !n || first+n-1>x.maxPorts || (next && next<4+count) ||
                   at+16+4*count>kXhciBytes) return false;
                const uint32_t mask=((1u<<n)-1)<<(first-1);
                if ((occupied&mask) || bus.rd(kXhci+at+4)!=0x20425355) return false;
                occupied|=mask;
                if(h>>24==3) {
                    if(candidate.port || n!=1)return false;
                    const unsigned minor=(h>>16)&255;
                    if (minor!=0 && minor!=0x10 && minor!=0x20) return false;
                    candidate.checkLanes=minor==0x20;
                    candidate.port=uint8_t(first);
                    if(!count) {
                        candidate.speed[4]=Rate::gen1;
                        if(minor>=0x10)candidate.speed[5]=Rate::gen2;
                    }
                    unsigned seen=0;
                    for(unsigned j=0;j<count;++j) {
                        auto p=bus.rd(kXhci+at+16+4*j);
                        unsigned id=p&15, exp=(p>>4)&3;
                        if(!id || (seen&(1u<<id)))return false;
                        seen|=1u<<id;
                        if((p&0xc0) || !(p&0x100) || ((p>>14)&3)>1)continue;
                        uint64_t bps=p>>16;
                        for(unsigned k=0;k<exp;++k)bps*=1000;
                        if(bps==5000000000ull && !(p&0xc000))candidate.speed[id]=Rate::gen1;
                        if(minor>=0x10 && bps==10000000000ull && ((p>>14)&3)==1)candidate.speed[id]=Rate::gen2;
                    }
                }
            }
            if(!next) {
                if(!candidate.port)return false;
                *this=candidate;
                return true;
            }
            at+=4*next;
        }
        return false;
    }
};

struct LinkWatch {
    SpeedTable table{};
    Rate last=Rate::unknown, stable=Rate::unknown;
    uint64_t epoch=0, sampled=0, seen=0;
    unsigned cc=0;
    uint32_t portsc=0;
    unsigned consecutive=0;
    template<class Bus> Rate poll(HostSession<Bus> &h, const Xhci &x, const Session &s,uint64_t now) {
        auto &b=h.phy.bus;
        if(!h.safe || !h.live || !h.lease.active || !eligible(s) || !b.current(s) ||
           !b.glueClocked() || !h.phy.pipeRunning() ||
           prtcap(b.rd(hw::kDwc3+kGctl))!=kPrtcapHost || (h.phy.general()&(selectMask|disable)) ||
           !x.walked || !x.sane || !capsSane(x)) {
            *this={};return Rate::unknown;
        }
        if(epoch!=s.generation || cc!=s.cc) { *this={};epoch=s.generation;cc=s.cc; }
        auto op=kXhci+x.capLength;
        const auto cmd=b.rd(op+kOpUsbCmd);
        bool running=(cmd&(kUsbCmdRun|kUsbCmdHcrst))==kUsbCmdRun &&
                     !(b.rd(op+kOpUsbSts)&(kUsbStsHalted|kUsbStsCnr|kUsbStsHce|kUsbStsHse));
        if(!running || (!table.port && !table.discover(b,x)) || table.port>x.maxPorts) {
            *this={};return Rate::unknown;
        }
        auto port=op+kOpPortBase+(table.port-1)*kOpPortStride;
        portsc=b.rd(port);
        Rate rate=table.speed[portSpeed(portsc)];
        // For USB 3.2 a 10 Gbit/s PSI can mean Gen1x2. PORTLI must
        // confirm one lane in each direction before calling it Gen2x1.
        if (table.checkLanes && rate==Rate::gen2 &&
            ((b.rd(port+8)>>16)&255)!=0x11) rate=Rate::unknown;
        constexpr uint32_t connected=kPortCcs|kPortPed|kPortPp;
        if((portsc&(connected|kPortPr|kPortOca|kPortWpr|kPortCas|kPortCec|kPortCsc))!=connected ||
           portLinkState(portsc)>3 || !b.current(s) || !h.phy.pipeRunning())rate=Rate::unknown;
        // U1/U2/U3 may retain a link but cannot by themselves prove training.
        if(rate==Rate::unknown || now<seen || now-seen>2000 || last!=rate) {
            consecutive=0;stable=Rate::unknown;
        }
        seen=now;
        if (stable==Rate::unknown && portLinkState(portsc)!=0) consecutive=0;
        last=rate;
        if(rate!=Rate::unknown && portLinkState(portsc)==0 && (!consecutive || now-sampled>=20)) {
            sampled=now;
            if(consecutive<2)++consecutive;
            if(consecutive==2)stable=rate;
        }
        return stable;
    }
};
}
