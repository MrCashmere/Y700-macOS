// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Only included by the Y700 build. PBM uses its WLS namespace for the second
// USB-C input on this board. The namespace does not imply wireless charging.
#pragma once
#include "BatteryWire.h"
#include "ChargeContract.h"
#include "PowerValues.h"

namespace erhaipower {
struct Y700Input {
    bool online, contractKnown;
    unsigned port, mv, ma, maxMa;
};
inline Y700Input y700Input(const PbmState &b,const Sm8750ChargeContract &c,uint64_t now) {
    auto field=[&](int id) -> int32_t {return pagani_bm_has(&b,id)?b.value[id]:0;};
    const bool status=c.linked && !c.quarantined && !c.connector_event &&
                      sm8750_contract_status_fresh(&c,now);
    auto measure=[&](unsigned port,int online,int voltage,int current,int limit) {
        Y700Input input{};
        const int32_t uv=field(voltage), ua=field(current), maxUa=field(limit);
        // Discard sentinels, stale plug reports and our own OTG output. An
        // adapter type, voltage or charge status alone never proves attachment.
        if(field(online)!=1 || uv<3500000 || uv>22000000 ||
           (status && c.connector==port && (!c.connected || !c.sink))) return input;
        input.online=true;
        input.port=port;
        input.mv=unsigned(uv/1000);
        if(ua>0 && ua<=10000000) input.ma=unsigned(ua/1000);
        if(maxUa>0 && maxUa<=10000000) input.maxMa=unsigned(maxUa/1000);
        return input;
    };
    auto usb=measure(1,PbmUsbOnline,PbmUsbVoltage,PbmUsbCurrent,PbmUsbCurrentMax);
    auto shortEdge=measure(2,PbmWlsOnline,PbmWlsVoltage,PbmWlsCurrent,PbmWlsCurrentMax);
    // One input at a time. Do not add both readings or borrow an adapter
    // rating, RDO or source capability list from the other connector.
    auto in=shortEdge.online && (!usb.online ||
             uint64_t(shortEdge.mv)*shortEdge.ma>uint64_t(usb.mv)*usb.ma) ? shortEdge : usb;
    if(!in.online || !status || c.connector!=in.port || !c.pd || c.last_error ||
       !sm8750_contract_fresh(&c,now)) return in;
    Sm8750ContractDecoded decoded{};
    if(!sm8750_contract_decode(c.source_pdo,c.pdos,c.rdo,&decoded) ||
       decoded.protocol!=c.protocol || decoded.object!=c.object ||
       decoded.mv!=c.mv || decoded.ma!=c.ma) return in;
    // Reject a stale higher voltage contract across a return to default VBUS.
    unsigned delta=c.mv>in.mv?c.mv-in.mv:in.mv-c.mv;
    in.contractKnown=delta*5<=c.mv;
    return in;
}

inline AdapterKind y700Adapter(const Y700Input &in,const PbmState &b,const Sm8750ChargeContract &c) {
    if(!in.online) return AdapterKind::None;
    if(in.contractKnown) return c.protocol==SM8750_CONTRACT_PPS ? AdapterKind::UsbPdPps : AdapterKind::UsbPd;
    if(in.port==1 && pagani_bm_has(&b,PbmUsbAdapter)) {
        switch(b.value[PbmUsbAdapter]) {
        case 1:return AdapterKind::UsbHost;
        case 2:case 9:return AdapterKind::Dedicated;
        case 3:return AdapterKind::UsbCdp;
        }
    }
    return AdapterKind::TypeC;
}
inline void y700MapInput(PowerValues &p,const Y700Input &in,const PbmState &b,const Sm8750ChargeContract &c) {
    p.online=in.online;
    p.contractKnown=in.contractKnown;
    if(!in.online) return;
    p.adapterKind=y700Adapter(in,b,c);
    p.mv=in.contractKnown?c.mv:in.mv;
    p.ma=in.contractKnown?c.ma:in.maxMa;
    p.watts=(uint64_t(p.mv)*p.ma+500000)/1000000;
    p.systemVoltageInMv=in.mv;
    p.systemCurrentInMa=in.ma;
    p.systemPowerInMw=(uint64_t(in.mv)*in.ma+500)/1000;
    if(in.contractKnown)
        p.hvcCount=decodeUsbHvcMenu(c.source_pdo,c.pdos,p.hvcMenu,c.object,&p.hvcIndex);
}
}
