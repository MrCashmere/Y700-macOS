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

enum { NO_SCAN, CHECK_SIBLING, CHECK_BEHIND_CHARGER, RECHECK_PC,
       CONFIRM_HOST_1, CONFIRM_HOST_2 };
static struct {
    unsigned pending, selected, looking, last_flags, last_error, draining;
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

// A change on the unused socket still needs its own GET_STATUS and ACK.
// Only do this between commands, with a recent, non-charging host owner.
// Keep its published bytes untouched and unavailable while connector names
// the other socket. Never cache or reinstate a charging authorization.
static int drain_other(Sm8750ChargeContract *c, unsigned id, uint64_t now)
{
    unsigned partner = c->status_flags >> 29;
    if (c->stage != Sm8750ContractIdle || ports.looking || ports.draining ||
        !ports.selected || ports.selected != c->connector || id == ports.selected ||
        c->connector_event || c->wanted || c->last_error || !c->connected ||
        c->valid || c->sink || c->pd || !(c->status_flags & (1u << 21)) ||
        (partner != 2 && partner != 4) || !sm8750_contract_status_fresh(c, now) ||
        now - c->updated_ms >= 5000) return 0;
    ports.draining = id;
    c->status_valid = 0;
    c->connector = (uint8_t)id;
    c->connector_event = 1;
    c->stage = Sm8750ContractStatus;
    return 1;
}

// Reached only after the codec validates CCI, reply type and status length.
static int drain_status(Sm8750ChargeContract *c, unsigned flags)
{
    if (!ports.draining || c->stage != Sm8750ContractStatus ||
        c->connector != ports.draining || !c->connector_event) return 0;
    (void)flags;
    LOG("sibling port=%u flags=%08x owner=%u\n", c->connector, flags, ports.selected);
    sm8750_contract_ack_stage(c, Sm8750ContractCommit, 1);
    return 1;
}

static int commit_selected(Sm8750ChargeContract *c, uint64_t now)
{
    if (ports.draining) {
        c->connector = (uint8_t)ports.selected;
        ports.draining = 0;
        c->stage = Sm8750ContractIdle;
        // Never extend the old timestamp. Recheck the owner on expiry,
        // a queued refresh, or an interleaved connector indication.
        if (ports.pending || c->wanted || now < c->updated_ms || now - c->updated_ms >= 5000) {
            c->wanted = 1;
            return 1;
        }
        c->status_valid = 1;
        return 2;
    }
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
    // Both connector orders occur. Only a USB peripheral may preempt
    // a PC (DFP, tablet sinking), never another host session. A dock
    // can itself supply power. Confirm the same connector after the ACK
    // before changing GPIO29 or exposing any of its contract to clients.
    int other_pc = ports.selected && ports.selected != id &&
                   (ports.last_flags >> 13) == 1 && !(ports.last_flags & (1u << 4));
    int usb_host = data && usb_flag && (partner == 2 || partner == 4);
    if (other_pc && usb_host) {
        unsigned confirm = id == 1 ? CONFIRM_HOST_1 : CONFIRM_HOST_2;
        if (ports.looking != confirm) {
            ports.looking = confirm;
            query(c, id, 0);
            return 1;
        }
        LOG("USB host confirmed port=%u PC=%u flags=%08x\n", id, ports.selected, c->stage_flags);
    } else if (ports.selected && id != ports.selected) {
        LOG("keep owner=%u sibling=%u flags=%08x\n", ports.selected, id, c->stage_flags);
        ports.looking = NO_SCAN;
        query(c, ports.selected, 0);
        return 1;
    }
    if (pure_pd_charger && (partner == 2 || partner == 4)) {
        // Mask non-USB partner type so Sm8750UsbHost never enters host mode for a pure charger,
        // while preserving connected, sink, PD opmode, RDO, and PDO contract fields for ErhaiPower.
        c->stage_flags &= 0x1fffffffu;
        // UsbcObservation copies the wire bytes, not status_flags. Keep the
        // two views consistent without touching the RDO or the change bits.
        sm8750_contract_put32(c->stage_status_raw, c->stage_flags);
    }
    if (data && !select_data(id)) {
        LOG("mux unavailable for port %u\n", id);
        sm8750_contract_fail(c, SM8750_CONTRACT_CHANGED, 0);
        return -1;
    }
    if (ports.selected != (data ? id : 0) || ports.last_flags != (c->stage_flags >> 16))
        LOG("status port=%u flags=%08x count=%u selected=%u\n",
            id, c->stage_flags, c->cap_connectors, data ? id : 0);
    int lost_data = ports.selected && !data;
    int probe_pc = (!ports.selected || ports.looking == RECHECK_PC) &&
                   data && partner == 1 && c->stage_sink;
    if (ports.looking == RECHECK_PC) ports.looking = NO_SCAN;
    ports.selected = data ? id : 0;
    ports.last_flags = c->stage_flags >> 16;
    // A PC found first at startup, or a PC event interrupting the dock
    // query, can hide a dock. Probe once, then reread the PC on a miss.
    if (probe_pc && c->cap_connectors >= 2 && !ports.looking) {
        query(c, 3 - id, 0);
        return 1;
    }
    // Preserve a confirmed disconnect until the worker has published the
    // presence counter. Querying the PC immediately would hide that edge,
    // turn an unplug into a role change and leave ControllerLoan latched.
    // The next refresh reads this socket again before scanning its sibling.
    if (lost_data && !c->stage_connected && c->cap_connectors >= 2) {
        ports.looking = NO_SCAN;
        sm8750_contract_publish(c, now);
        sm8750_contract_refresh(c);
        return 2;
    }
    // A controller reset can clear both change bits. Check the other socket
    // once before publishing an empty bus, also on a confirmed disconnect.
    // A charger can also hide an already present dock at boot. Probe once
    // and re-read the charger if the sibling was empty. Never loop on two
    // chargers or rescan on every periodic PD refresh.
    if (ports.looking == CONFIRM_HOST_1 || ports.looking == CONFIRM_HOST_2)
        ports.looking = NO_SCAN;
    if (c->cap_connectors >= 2 && pure_pd_charger && !ports.looking &&
        (!c->seq || lost_data)) {
        ports.looking = CHECK_BEHIND_CHARGER;
        query(c, 3 - id, 0);
        return 1;
    }
    if (!c->stage_connected && c->cap_connectors >= 2 && ports.looking != CHECK_SIBLING) {
        ports.looking = CHECK_SIBLING;
        query(c, 3 - id, 0);
        return 1;
    }
    ports.looking = NO_SCAN;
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
        if (ports.draining) c->connector = (uint8_t)ports.selected;
        ports.draining = ports.pending = ports.looking = c->connector_event = 0;
        return r;
    }
    if (r && ports.pending && c->initialized && !c->in_flight && !c->wire &&
        c->stage != Sm8750ContractAck && !c->quarantined) {
        unsigned id = ports.pending;
        // A second CCI may arrive in the ACK that consumed the dock
        // event. Service it first. If the owner is still a PC, restart
        // the sibling probe from scratch, never reuse a partial STATUS.
        int interrupted = id == ports.selected &&
                          (c->connector != id || ports.looking == RECHECK_PC);
        ports.pending = 0;
        ports.looking = interrupted ? RECHECK_PC : NO_SCAN;
        if (id > c->cap_connectors) {
            sm8750_contract_fail(c, SM8750_CONTRACT_CCI, 0);
            return -1;
        }
        if (!drain_other(c, id, now)) query(c, id, 1);
        return 1;
    }
    if (c->status_valid) ports.last_error = 0;
    return r;
}

#ifdef MODEL
unsigned model_mux(void) { return (mux[0]&0x200) ? 1+((mux[1]>>1)&1) : 0; }
#endif
