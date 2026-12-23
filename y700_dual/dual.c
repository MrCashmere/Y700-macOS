// SPDX-License-Identifier: BSD-2-Clause-Patent
// The single ErhaiPower worker owns both connectors on the TB322FU.
#include <stdint.h>
#include <stddef.h>
#include "Y700Contract.h"
_Static_assert(offsetof(Sm8750ChargeContract, connector)==10 &&
               offsetof(Sm8750ChargeContract, connector_event)==0xa7 &&
               offsetof(Sm8750ChargeContract, pdo_origin)==0x131 &&
               sizeof(Sm8750ChargeContract)==0x138, "unexpected v0.14.0 contract ABI");

#ifndef MODEL
extern void IOLog(const char *, ...);
#define LOG(...) IOLog("Y700 UCSI: " __VA_ARGS__)
#else
#define LOG(...) ((void)0)
#endif

static struct {
    unsigned pending, selected, looking, last_flags, last_error;
} ports;

// TB322FU vendor_boot, ucsi_qti_glink.ko ucsi_callback +0x494..0x558:
// C1 only or both -> low, C2 only -> high, followed by 10 x 1 ms.
// live.dts:12853 TLMM GPIO29, pinctrl-sun.ko sun_groups[29] CTL/IO.
#ifndef MODEL
extern uintptr_t ml_io_map(uint64_t, uintptr_t);
extern void IOSleep(unsigned);
static volatile uint32_t *mux;
#else
static volatile uint32_t model_pin[2]={1,0};
static volatile uint32_t *mux=model_pin;
#endif
static int select_data(unsigned id)
{
    if (id != 1 && id != 2) return 0;
#ifndef MODEL
    if (!mux) {
        uintptr_t map = ml_io_map(0x0f11c000, 0x4000);
        if (!map) return 0;
        mux = (volatile uint32_t *)(map + 0x1000);
    }
#endif
    // Sm8750TlmmPins.h: refuse alternate functions and island-owned pins.
    uint32_t ctl=mux[0], level=(id-1u)<<1;
    if ((ctl & 0x3c) || (ctl & 0x1800)==0x800) return 0;
    if ((ctl & 0x200) && (mux[1]&2)==level) return 1;
    mux[1]=level;
#ifndef MODEL
    __builtin_arm_dsb(15);
#endif
    mux[0]=ctl | 0x200;
#ifndef MODEL
    __builtin_arm_dsb(15);
    IOSleep(10);
#endif
    LOG("mux port=%u ctl=%08x io=%08x\n", id, mux[0], mux[1]);
    return (mux[0]&0x23c)==0x200 && (mux[1]&2)==level;
}

static void query(Sm8750ChargeContract *c, unsigned id, int event)
{
    sm8750_contract_invalidate(c, SM8750_CONTRACT_CHANGED, 1);
    c->connector = (uint8_t)id;
    c->stage = Sm8750ContractStatus;
    c->wire = 0;
    c->stage_pdos = 0;
    c->connector_event = (uint8_t)event;
}

// Called after the upstream checks of owner, transaction, version and BUSY.
// CCI[7:1] is a change notification, not the ID of the command's reply.
static unsigned route_change(Sm8750ChargeContract *c, unsigned cci)
{
    unsigned id = (cci >> 1) & 127;
    if (!id || id > 2 || (c->cap_connectors && id > c->cap_connectors))
        return cci;
    if (cci & ((1u<<25)|(1u<<26)|(1u<<27)|(1u<<30)))
        return cci;
    if (c->connector_event && id == c->connector &&
        !(c->stage == Sm8750ContractAck && (c->command & (1u<<16)) && (cci & (1u<<29))))
        return cci;
    if (ports.pending != id)
        LOG("CCI=%08x change=%u query=%u selected=%u count=%u stage=%u\n",
            cci, id, c->connector, ports.selected, c->cap_connectors, c->stage);
    ports.pending = id;
    // Leave command completion, errors and payload untouched. The event is
    // ACKed only by a fresh STATUS transaction targeting the indicated ID.
    return cci & ~0xfeu;
}

static int commit_selected(Sm8750ChargeContract *c, uint64_t now)
{
    if (ports.pending) {
        c->stage = Sm8750ContractIdle;
        return 1;
    }
    unsigned id = c->connector;
    unsigned partner = c->stage_flags >> 29;
    // Match stock Lenovo ucsi_qti_glink.ko (ucsi_callback +0x174..0x2f8):
    // A PD/PPS sink charger often sets PartnerType=UFP(2) with PartnerFlags.USB(bit 21)=0.
    // Treat it as power-only so it neither claims the shared GPIO 29 data mux nor triggers
    // bogus xHCI host mode on the charger port, leaving the other port free for peripherals.
    int usb_flag = (c->stage_flags & (1u << 21)) != 0;
    int pure_pd_charger = c->stage_connected && c->stage_sink && c->stage_pd && !usb_flag;
    int data = c->stage_connected && !pure_pd_charger && (partner == 1 || partner == 2 || partner == 4);
    if (ports.selected && id != ports.selected && !(id==1 && data)) {
        // An event on the inactive port cannot replace the live data path.
        query(c, ports.selected, 0);
        return 1;
    }
    if (pure_pd_charger && (partner == 2 || partner == 4)) {
        // Mask non-USB partner type so Sm8750UsbHost never enters host mode for a pure charger,
        // while preserving connected, sink, PD opmode, RDO, and PDO contract fields for ErhaiPower.
        c->stage_flags &= 0x1fffffffu;
    }
    if (data && !select_data(id)) {
        LOG("mux unavailable for port %u\n", id);
        sm8750_contract_fail(c, SM8750_CONTRACT_CHANGED, 0);
        return -1;
    }
    if (ports.selected != (data ? id : 0) || ports.last_flags != (c->stage_flags >> 16))
        LOG("status port=%u flags=%08x count=%u selected=%u\n",
            id, c->stage_flags, c->cap_connectors, data ? id : 0);
    ports.selected = data ? id : 0;
    ports.last_flags = c->stage_flags >> 16;
    // A controller reset can clear both change bits. Check the other socket
    // once before publishing an empty bus, also on a confirmed disconnect.
    if (!c->stage_connected && c->cap_connectors >= 2 && !ports.looking) {
        ports.looking = 1;
        query(c, 3 - id, 0);
        return 1;
    }
    ports.looking = 0;
    sm8750_contract_publish(c, now);
    return 2;
}

int y700_receive(Sm8750ChargeContract *c, uint64_t now, const uint8_t *buf, uint32_t length)
{
    if (c->stage == Sm8750ContractProbe && !c->initialized)
        ports = (typeof(ports)){0};
    int r = sm8750_contract_receive(c, now, buf, length);
    if (r < 0) {
        if (ports.last_error != (unsigned)c->last_error)
            LOG("error=%d CCI=%08x id=%u ports=%u\n", c->last_error, c->cci,
                c->connector, c->cap_connectors);
        ports.last_error = (unsigned)c->last_error;
        ports.pending = ports.looking = c->connector_event = 0;
        return r;
    }
    if (r && ports.pending && c->initialized && !c->in_flight && !c->wire &&
        c->stage != Sm8750ContractAck && !c->quarantined) {
        unsigned id = ports.pending;
        ports.pending = ports.looking = 0;
        if (id > c->cap_connectors) {
            sm8750_contract_fail(c, SM8750_CONTRACT_CCI, 0);
            return -1;
        }
        query(c, id, 1);
        return 1;
    }
    if (c->status_valid) ports.last_error = 0;
    return r;
}

#ifdef MODEL
unsigned model_mux(void) { return (mux[0]&0x200) ? 1+((mux[1]>>1)&1) : 0; }
#endif
