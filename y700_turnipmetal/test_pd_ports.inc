// SPDX-License-Identifier: BSD-2-Clause-Patent
// Follow the same STATUS through the mux, raw host observation and PowerKit report.
#include "DpOutputPolicyTm03.h"
extern "C" void reset_mux();
extern "C" unsigned model_mux();
extern "C" void *IOLockAlloc() { return new std::mutex; }
extern "C" void IOLockFree(void *p) { delete static_cast<std::mutex *>(p); }
extern "C" void IOLockLock(void *p) { static_cast<std::mutex *>(p)->lock(); }
extern "C" void IOLockUnlock(void *p) { static_cast<std::mutex *>(p)->unlock(); }
extern "C" int y700_accessory_switch(unsigned port,unsigned mode) {
    assert(port==1 && (mode==0 || mode==3));
    return 1;
}
extern "C" int y700_accessory_poll(unsigned,unsigned) { assert(false); }

static Sm8750PortEvent publishPan(unsigned pin,bool high) {
    uint8_t pan[32]{12,128,0,0,2,0,0,0,0x16,0,1,0xff,0,1,3,0,0,0,1,0xff};
    pan[14]=pin%2 ? 2 : 3;
    pan[20]=uint8_t(pin | (high ? 0x40 : 0));
    sm8750_port_publish(pan,sizeof pan);
    Sm8750PortEvent event{};
    assert(y700_dp_snapshot(&event)==1 && event.sequence==sm8750_port_seen());
    return event;
}

namespace report {
constexpr unsigned pdUp=0x1fffffff, slots=1;
static struct {
    uint32_t epoch=1, pd=7;
    bool ready=true;
    Sm8750ChargeContract contract{};
} session;
static struct {
    uint64_t value=0;
    bool setProperty(const char *key,uint64_t v,unsigned bits) {
        assert(!locked && !strcmp(key,Y7_USB_ROUTE) && bits==64);
        value=v;
        return true;
    }
    void removeProperty(const char *) { assert(false); }
} registry;
static struct {
    decltype(registry) *service=&registry;
    IOLock *lock=&gate;
    unsigned count=0, head=0, epoch=1;
    struct { uint8_t bytes[12]; } inbox[slots]{};
    bool up=true;
} runtime;
static uint64_t clockMs;
static uint64_t uptimeMs() { return clockMs; }
#include "UsbPublish.inc"
}
extern "C" uint32_t sm8750_qrtr_charger_pd(uint32_t *pd) { *pd=7; return report::pdUp; }

static void sample(ColdPpm &p,Manager &m,unsigned port,unsigned reason,unsigned users) {
    m.now=p.now;
    const auto o=y700_data_view(&p.c,true,p.now);
    const bool fresh=observePort(m.w,o,p.now);
    m.follow(fresh);
    assert(y700_dock_users()==users && m.guard==bool(users&DockLoan));
    report::session.contract=p.c;
    report::clockMs=p.now;
    report::syncUsbRoute();
    const auto word=report::registry.value;
    assert((word&3)==port && ((word>>2)&15)==reason);
    assert(bool(word&Y7UsbRole)==bool(users&DockRole) && bool(word&Y7UsbLoan)==m.guard);
    if (port) assert(fresh && port==model_mux() && p.c.connector==port);
    step(users!=0);
}

static void supply(const ColdPpm &p,unsigned id,bool contract) {
    PbmState b{};
    const auto on=id==1 ? PbmUsbOnline : PbmWlsOnline;
    const auto volts=id==1 ? PbmUsbVoltage : PbmWlsVoltage;
    b.valid=pagani_bm_bit(on)|pagani_bm_bit(volts);
    b.value[on]=1;
    b.value[volts]=9000000;
    const auto in=erhaipower::y700Input(b,p.c,p.now);
    assert(in.online && in.port==id && in.contractKnown==contract);
}

static int pdPorts() {
    snapshotLock=&gate;
    dockRegister();
    constexpr unsigned usb=1u<<21, alt=1u<<22, hid=0x40390000, pc=0x202b0004;
    for (unsigned version:{0x110u,0x200u,0x210u}) for (unsigned partner:{2u,4u}) {
        const unsigned charger=(partner<<29)|0xb0000;
        for (unsigned id:{1u,2u}) {
            reset_mux();
            ColdPpm p;
            Manager m;
            p.version=version;
            p.connectors=2;
            p.flags[id]=charger;
            p.finish();
            const auto creates=root.creates;
            for (unsigned i=0;i<3;i++) {
                sample(p,m,0,Y7UsbPower,0);
                assert(!model_mux() && !m.releases && !m.rs.deadline() && root.creates==creates);
                assert(p.c.pd && p.c.rdo && p.c.pdos && p.c.sink && !m.w.ucsi.partnerType);
                supply(p,id,true);
                p.now+=m.rs.debounceMs;
            }
            const auto first=p.commands.size();
            const auto published=p.c.seq;
            sm8750_contract_refresh(&p.c);
            p.finish();
            assert(p.c.seq==published+1 && !model_mux());
            for (auto i=first;i<p.commands.size();++i)
                if ((p.commands[i]&255)==0x12) assert(((p.commands[i]>>16)&127)==id);
            // USB capability can arrive on the same powered cable without a detach.
            p.flags[id]|=usb;
            p.plug(id);
            p.finish();
            sample(p,m,id,Y7UsbPeripheral,DockRole);
            assert(!m.releases);
            p.now+=m.rs.debounceMs;
            sample(p,m,id,Y7UsbPeripheral,DockRole|DockLoan);
            supply(p,id,true);
            assert(m.gLive.active && m.releases==1);
            p.now=p.c.updated_ms+Y7UsbFreshMs+1;
            sample(p,m,0,Y7UsbExpired,DockLoan);
            assert(!m.reclaims);
            p.flags[id]=charger;
            p.plug(id);
            p.finish();
            sample(p,m,0,Y7UsbPower,0);
            assert(m.reclaims==1 && !m.gLive.active && y700LoanAvailable(m.gLoan));
        }
        reset_mux();
        ColdPpm p;
        Manager m;
        p.version=version;
        p.connectors=2;
        p.flags[1]=charger;
        p.finish();
        sample(p,m,0,Y7UsbPower,0);
        p.flags[2]=hid;
        p.plug(2);
        p.finish();
        sample(p,m,2,Y7UsbPeripheral,DockRole);
        p.now+=m.rs.debounceMs;
        sample(p,m,2,Y7UsbPeripheral,DockRole|DockLoan);
        supply(p,1,false);
        // The PPM reset can lose both connector indications. The power
        // worker relinks without resetting the publication sequence.
        const auto seq=p.c.seq;
        sm8750_contract_timeout(&p.c,p.now);
        sample(p,m,0,Y7UsbUnknown,DockLoan);
        sm8750_contract_link(&p.c,1);
        assert(p.c.seq==seq && !p.event);
        p.finish();
        assert(p.c.seq==seq+1 && p.c.connector==2 && !p.c.sink);
        sample(p,m,2,Y7UsbPeripheral,DockRole|DockLoan);
        assert(!m.reclaims && m.releases==1);
        supply(p,1,false);
        p.flags[1]|=alt;
        p.plug(1);
        p.finish();
        sample(p,m,2,Y7UsbPeripheral,DockRole|DockLoan);
        assert(y700_dp_attached() && y700_dp_alt_mode() && !m.reclaims);
        p.flags[2]=0;
        p.plug(2);
        p.finish();
        sample(p,m,0,Y7UsbPower,0);
        assert(m.reclaims==1 && m.releases==1 && model_mux()==2);
        supply(p,1,true);
        // A DP-only sink keeps PAN, HPD and the long-edge lease without a USB loan.
        const auto pan=publishPan(3,true);
        y700dp::Reports reports;
        y700dp::Lease lease;
        assert(reports.accept(&pan) && lease.acquire(reports.port) && lease.lanes==4);
        change(DockDisplay,true);
        sm8750_contract_refresh(&p.c);
        p.finish();
        sample(p,m,0,Y7UsbPower,DockDisplay);
        Sm8750PortEvent current{};
        assert(lease.current(reports.port) && y700_dp_alt_mode() && y700_dp_snapshot(&current)==1);
        assert(m.w.ucsi.partnerFlags==sm8750ucsi::kPartnerFlagAltMode);
        assert(current.sequence==pan.sequence && y700pan::displayReady(current.data,current.length));
        assert(model_mux()==2 && m.releases==1);
        p.flags[2]=pc;
        p.plug(2);
        p.finish();
        sample(p,m,2,Y7UsbPc,DockDisplay);
        assert(lease.current(reports.port) && !m.hostRole);
        p.flags[1]|=usb;
        const auto mixed=publishPan(4,true);
        assert(reports.accept(&mixed) && !lease.current(reports.port) && y700dp::mixed(reports.port));
        lease.release();
        assert(lease.acquire(reports.port) && lease.lanes==2);
        p.plug(1);
        p.finish();
        sample(p,m,1,Y7UsbPreferred,DockDisplay|DockRole);
        p.now+=m.rs.debounceMs;
        sample(p,m,1,Y7UsbPreferred,DockDisplay|DockRole|DockLoan);
        assert(lease.current(reports.port) && m.releases==2);
        p.flags[1]=0;
        p.plug(1);
        p.finish();
        sample(p,m,2,Y7UsbPc,DockDisplay);
        assert(!lease.current(reports.port) && !y700_dp_snapshot(&current) && m.reclaims==2);
        lease.release();
        change(DockDisplay,false);
        step(false);
    }
    assert(!failures && root.creates==root.releases);
    std::printf("PASS PD sinks, late docks, sibling HID/PC, DP-only lease and mixed dock (%u wire checks)\n",checks);
    return 0;
}
