// SPDX-License-Identifier: BSD-2-Clause-Patent
// Run the staged wire decoder, dual-port selector and the worker's board policy together.
#include "Y700Supply.h"
#include "BoardCharge.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>

using namespace erhaipower;
using FwSource = EldenFirmwareProtectionSource;

static EldenChargeControlRequest request(unsigned mode, bool clear = false) {
    EldenChargeControlRequest r{};
    r.hasMode = r.modeNumber = !clear;
    r.modeValue = mode;
    r.hasClearFwCtrl = r.clearFwCtrlNumber = clear;
    r.clearFwCtrlValue = 1;
    return r;
}

struct Replay {
    BoardCharge c{};
    PbmState b{};
    Sm8750ChargeContract port{};
    uint64_t times[PbmFields]{};
    uint64_t now = 100;
    int data[PbmFields]{};
    uint8_t tx[24]{}, rx[24]{};

    explicit Replay(bool optIn = true) {
        data[PbmPresent] = 1;
        data[PbmStatus] = 3;
        data[PbmChargeType] = 1;
        data[PbmCapacity] = 8000;
        data[PbmCurrent] = 0;
        data[PbmChargeLimit] = data[PbmChargeLimitMax] = kEldenFccStockUA;
        data[PbmHealth] = 1;
        data[PbmProbe12] = data[PbmTemperature] = 3000;
        data[PbmProbe13] = 2;
        data[PbmVoltage] = 4100000;
        data[PbmChargeCounter] = 5100000;
        data[PbmDesign] = data[PbmFull] = 7200000;
        data[PbmUsbOnline] = 1;
        data[PbmUsbVoltage] = 9050000;
        data[PbmWlsVoltage] = 9200000;
        data[PbmWlsCurrentMax] = 2400000;
        data[PbmChgCtrlEn] = 1;
        data[PbmChgCtrlStart] = 76;
        data[PbmChgCtrlEnd] = 80;
        data[PbmLenovoChgEn] = 0;
        data[PbmLenovoBpNormal] = data[PbmLenovoBpEu] = 95100;
        c.enabled = optIn;
        reset(true);
        refresh();
        assert(!c.valid && !b.queued);
        refresh();
        assert(c.valid && !b.queued && b.layout == PbmLayoutOplus);
    }
    void reset(bool up) {
        erhai_battery_init(&b);
        memset(times,0,sizeof times);
        c.reset(b,up,now);
    }
    bool online() const {return y700Input(b,port,now).online;}
    bool send(unsigned mode, bool clear=false) {
        auto r = request(mode,clear);
        if (judgeEldenControls(r,c.enabled,true) != EldenControlAnswer::Apply) return false;
        return c.request(r,++now);
    }
    void prepareReply() {
        memcpy(rx, tx, sizeof tx);
        pbat_put32(rx+12,pbat_le32(tx+16));
        pbat_put32(rx+16,0);
        pbat_put32(rx+20,0);
    }
    void refresh(int fail=-1, bool timeout=false, bool slow=true, bool follow=true) {
        assert(!b.queued && !b.set_in_flight);
        if (b.cursor >= PbmFields) pagani_bm_refresh(&b,slow);
        const uint32_t initial = b.cycles_done;
        unsigned count=0;
        while (b.cycles_done == initial) {
            assert(++count <= PbmFields);
            assert(pagani_bm_next(&b,tx) == 24);
            const int asked = b.cursor;
            const unsigned op = pbat_le32(tx+8), prop = pbat_le32(tx+16);
            assert(!pbat_le32(tx+12) && !pbat_le32(tx+20));
            switch (op) {
            case PBM_OP_LENOVO_GET: assert(prop >= 28 && prop <= 30); break;
            case PBM_OP_BATTERY_GET: assert(prop <= 21 || (prop >= 24 && prop <= 26)); break;
            case PBM_OP_USB_GET: assert(prop <= 7); break;
            case PBM_OP_WLS_GET: assert(prop == 0 || prop == 1 || prop == 3 || prop == 4); break;
            default: assert(false);
            }
            prepareReply();
            pbat_put32(rx+16,uint32_t(data[asked]));
            ++now;
            if (asked==fail && timeout) {
                pagani_bm_timeout(&b);
                assert(erhai_battery_receive(&b,rx,24) == PbmIgnored);
            } else {
                if (asked==fail) pbat_put32(rx+20,1);
                int result=erhai_battery_receive(&b,rx,24);
                assert(result==PbmAnswer || result==PbmCycleDone);
                if (asked!=fail) times[asked]=now;
            }
        }
        c.expire(now);
        auto generation=c.inputGeneration;
        c.step(b,times,y700Input(b,port,now).port,now,true);
        if (follow && c.inputGeneration!=generation) {
            assert(!b.queued && b.cursor<PbmFields && !c.controlReady(now));
            refresh(fail,timeout,true,false);
        }
    }
    void write(unsigned prop, uint32_t value, int result=0) {
        assert(b.queued==1 && c.model.inFlight && pagani_bm_next(&b,tx)==24);
        assert(c.canSend(b.flight,now));
        assert(pbat_le32(tx+8)==0x31 && pbat_le32(tx+16)==prop && pbat_le32(tx+20)==value);
        assert(!pagani_bm_next(&b,tx));
        prepareReply();
        assert(erhai_battery_receive(&b,rx,23)==PbmIgnored);
        pbat_put32(rx+12,prop+1);
        assert(erhai_battery_receive(&b,rx,24)==PbmIgnored);
        pbat_put32(rx+12,prop);
        pbat_put32(rx+8,PBM_OP_USB_SET);
        assert(erhai_battery_receive(&b,rx,24)==PbmIgnored);
        pbat_put32(rx+8,PBM_OP_BATTERY_SET);
        if (result==-60) pagani_bm_timeout(&b);
        else {
            pbat_put32(rx+20,uint32_t(result));
            assert(erhai_battery_receive(&b,rx,24)==PbmSetDone);
        }
        assert(erhai_battery_receive(&b,rx,24)==PbmIgnored);
        c.ack(b,++now);
        assert(!c.model.inFlight || (prop==10 && !result && c.fccReadback));
        if (prop==10 && result==0) data[PbmChargeLimit]=int(value);
    }
};

static void restrictions() {
    Replay ro(false);
    assert(ro.c.firmware.held && ro.c.firmware.source==FwSource::BattmgrChargeCtrl);
    assert(!ro.send(1) && !ro.send(0,true) && !ro.c.controlReady(ro.now));
    assert(pagani_bm_set(&ro.b,0x31,10,0,Y700_FCC_TAG)==-2);
    assert(pagani_bm_set(&ro.b,0x31,24,0,Y700_FW_TAG)==-2);
    auto r = request(0,true);
    r.hasMode = r.modeNumber = true;
    assert(judgeEldenControls(r,true,true)==EldenControlAnswer::BadArgument);
    r = request(2);
    assert(judgeEldenControls(r,true,false)==EldenControlAnswer::NotPrivileged);
    r.hasLimit = r.limitNumber = true;
    assert(judgeEldenControls(r,true,true)==EldenControlAnswer::BadArgument);
    Replay on;
    for (unsigned op : {0x30u,0x31u,0x32u,0x33u,0x34u,0x36u,0x60u,0x61u})
        for (unsigned prop=0; prop<128; ++prop)
            for (unsigned val : {0u,1u,42u,Y700_FCC_CEILING})
                for (unsigned tag : {0u,Y700_FW_TAG,Y700_FCC_TAG}) {
                    if (op==0x31 && prop==10 && tag==Y700_FCC_TAG && (val==0 || val==Y700_FCC_CEILING)) continue;
                    assert(pagani_bm_set(&on.b,op,prop,val,tag)==-2);
                }
    on.b.queue[0]={0x61,29,0,Y700_FW_TAG};
    on.b.queued=1;
    assert(!pagani_bm_next(&on.b,on.tx) && !on.b.sets_sent);
    puts("PASS read-only observer, caller and payload restrictions, PBM queue and wire allow list");
}

static void firmware() {
    Replay a;
    assert(a.c.canRequest(a.now));
    assert(a.send(0));
    a.refresh();
    assert(!a.b.queued && a.c.canRequest(a.now));
    assert(a.send(0,true));
    assert(!a.send(0,true));
    a.c.step(a.b,a.times,true,++a.now,true); // snapshots before the click do not qualify
    assert(!a.b.queued && a.c.requested);
    a.refresh();
    assert(a.c.clearing() && !a.send(2));
    a.write(24,0);
    assert(a.c.verifying && !a.c.verified);
    a.data[PbmChgCtrlEn]=0;
    a.data[PbmLenovoChgEn]=1;
    a.refresh();
    assert(a.c.verified && !a.c.verifying && !a.c.firmware.configured && !a.b.queued);
    Replay stale;
    assert(stale.send(0,true));
    stale.refresh();
    stale.write(24,0);
    stale.refresh();
    assert(!stale.c.verified && !stale.c.verifying && !stale.b.queued);
    for (int result : {-60,1}) {
        Replay x;
        assert(x.send(0,true));
        x.refresh();
        x.write(24,0,result);
        x.refresh();
        assert(!x.b.queued && !x.c.requested && !x.c.verified && x.c.model.fwClearWritesFailed==1);
        x.now+=30000;
        x.refresh();
        assert(!x.b.queued); // a timeout is not authorization to retry
    }
    puts("PASS independent firmware clear, fresh second probe, ACK, readback, failure and no implicit retries");
}

static void rejections() {
    for (int field : {PbmStatus,PbmHealth,PbmChargeType,PbmPresent,PbmVoltage,PbmTemperature,PbmCapacity,
                      PbmCurrent,PbmChargeLimit,PbmChgCtrlEn,PbmChgCtrlStart,PbmChgCtrlEnd,PbmLenovoChgEn,
                      PbmLenovoBpNormal,PbmLenovoBpEu}) {
        for (bool timeout : {false,true}) {
            Replay x;
            assert(x.send(0,true));
            x.refresh(field,timeout);
            assert(!x.b.queued && !x.c.requested && !x.c.canRequest(x.now));
            if (field>=PbmChgCtrlEn) {
                assert(x.b.optional_errors==1 && !x.b.errors);
                assert(x.b.timeouts==unsigned(timeout));
            }
        }
    }
    const int invalid[][2] = {{PbmTemperature,4300},{PbmTemperature,-1},{PbmHealth,2},{PbmCapacity,0},
        {PbmCapacity,10001},{PbmCapacity,1000},{PbmPresent,0},{PbmStatus,4},{PbmVoltage,0},{PbmCurrent,INT32_MIN},
        {PbmLenovoBpNormal,176080},{PbmLenovoBpEu,140060},{PbmLenovoBpNormal,199001},
        {PbmLenovoChgEn,2},{PbmChgCtrlEn,2},{PbmChgCtrlStart,85},{PbmChgCtrlEnd,100},
        {PbmUsbOnline,0},{PbmChargeLimit,0},{PbmChargeLimit,5000000},{PbmChargeLimitMax,5000000}};
    for(auto &p : invalid) {
        Replay x;
        assert(x.send(0,true));
        x.data[p[0]]=p[1];
        x.refresh();
        assert(!x.b.queued && !x.c.requested && !x.c.canRequest(x.now));
    }
    Replay fault;
    fault.refresh(PbmChargeLimit);
    assert(!strcmp(fault.c.status(fault.now),"unknown-fcc") && !fault.send(1));
    fault.data[PbmChargeLimit]=6000000;
    fault.refresh();
    assert(!strcmp(fault.c.status(fault.now),"unsupported-fcc") && !fault.send(1));
    fault.data[PbmChargeLimit]=kEldenFccStockUA;
    fault.refresh();
    assert(fault.send(0,true));
    fault.now+=13000;
    fault.refresh();
    assert(!fault.b.queued && !fault.c.requested);
    Replay changed;
    assert(changed.send(0,true) && changed.send(0));
    changed.refresh();
    assert(!changed.b.queued);
    Replay reset;
    assert(reset.send(0,true));
    reset.reset(false);
    reset.reset(true);
    reset.refresh();
    reset.refresh();
    assert(!reset.b.queued && !reset.c.requested);
    puts("PASS failed/late probes, bad gauge/temperature, Lenovo-only windows, stale commands and unknown ceilings");
}

static void modes() {
    Replay x;
    assert(x.send(2));
    x.refresh(); x.write(10,0);
    x.data[PbmCapacity]=7700;
    x.refresh();
    assert(x.c.model.isHeld() && !x.b.queued);
    x.data[PbmCapacity]=7600;
    x.refresh(); x.write(10,x.c.original);
    x.data[PbmUsbOnline]=0;
    x.data[PbmWlsOnline]=1;
    x.refresh();
    assert(x.send(3));
    x.refresh(); x.write(10,0);
    x.data[PbmCapacity]=4000;
    x.refresh(); x.write(10,x.c.original);
    x.refresh();
    assert(x.send(1));
    x.refresh(); x.write(10,0);
    x.data[PbmCapacity]=1000;
    x.refresh(); x.write(10,x.c.original);
    x.data[PbmCapacity]=4200;
    x.port.linked=x.port.status_valid=x.port.connected=1;
    x.port.updated_ms=x.now; x.port.connector=2;
    x.refresh();
    assert(!x.online() && !x.b.queued);
    x.port.sink=1;
    x.refresh(); x.write(10,0);
    x.reset(false); x.reset(true);
    assert(x.c.mode==EldenChargeMode::Stock);
    x.refresh();
    if (!x.b.queued) x.refresh();
    x.write(10,kEldenFccStockUA);
    puts("PASS both USB-C inputs, OTG exclusion, all four modes, emergency SOC and reset recovery");
}

static void protection() {
    Replay x;
    assert(x.send(0,true));
    x.data[PbmTemperature]=4500;
    x.refresh(); x.write(10,0);
    x.refresh(PbmTemperature);
    assert(!x.b.queued && x.c.model.thermalHeld);
    x.data[PbmTemperature]=4350;
    x.refresh();
    assert(!x.b.queued && !x.c.canRequest(x.now));
    x.data[PbmTemperature]=4200;
    x.refresh(); x.write(10,kEldenFccStockUA);
    x.refresh();
    assert(!x.b.queued);
    Replay y;
    assert(y.send(1)); y.refresh(); y.write(10,0);
    y.data[PbmChargeLimit]=6000000;
    y.refresh();
    y.c.stop();
    y.c.step(y.b,y.times,true,++y.now,false);
    assert(!y.b.queued); // never raise an unrelated lower limit
    Replay z;
    assert(z.send(1)); z.refresh(); z.write(10,0);
    z.refresh(-1,false,false);
    z.c.stop();
    z.c.step(z.b,z.times,true,++z.now,false);
    z.write(10,kEldenFccStockUA,-60);
    z.c.step(z.b,z.times,true,++z.now,false);
    assert(!z.b.queued && z.c.model.needsRestore());
    puts("PASS thermal hold, shutdown restore, unexpected lower FCC and bounded failure");
}

#include "test_worker.inc"
#include "test_cycles.inc"
#include "test_incidents.inc"
#include "test_hotplug.inc"
#include "test_pressure.inc"

int main() {
    cadence();
    incidents();
    hotplug();
    pressure();
    probes();
    chargeworker::exercise();
    restrictions();
    firmware();
    rejections();
    modes();
    protection();
}
