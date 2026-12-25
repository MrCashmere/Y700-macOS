// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "DockSleep.h"
#include "PanelSleep.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>

static void powerKey() {
    using namespace sm8750policy;
    Config cfg{};
    cfg.act = true;
    for (bool dock : {false,true})
    for (bool sleeping : {false,true})
    for (auto screen : {Screen::off,Screen::on,Screen::unknown})
    for (unsigned held : {0u,kLongPressMs-1,kLongPressMs}) {
        Inputs in{};
        in.sleepOn = sleeping;
        in.screen = screen;
        Actions a;
        const char *why = nullptr;
        const auto key = Engine(cfg).powerKey(in,held,a,&why);
        unsigned queries = 0;
        const bool only = y700dp::displayOnly(a,key == Key::passThrough ? 1 : 0,
                                             [&]{++queries; return dock;});
        assert(only == (key == Key::sleep && dock));
        assert(queries == unsigned(key == Key::sleep));
    }
    Actions other;
    auto present = []{return true;};
    other.add(Kind::root,kLidSleepNow,"lid");
    assert(!y700dp::displayOnly(other,0,present));
    other.a[0].value = kSleepNow;
    assert(!y700dp::displayOnly(other,1,present));
    other.add(Kind::userActive,0,"wake");
    assert(!y700dp::displayOnly(other,0,present));
}

static void hotplug(bool hub) {
    using namespace y700dp;
    Sm8750PortEvent msg{1,kNotifyBytes,
        {12,128,0,0,2,0,0,0,0x16,0,1,0xff,0,1,2,0,0,0,1,0xff,0x43}};
    if (hub) {msg.data[14]=3; msg.data[20]=0x44;}
    Reports live;
    Retry retry;
    PanelSleep panel;
    uint32_t epoch=0;
    assert(live.accept(&msg) && route(live.port));
    for (unsigned turn=0; turn<100; ++turn) {
        live.reset=false;
        live.irq=true;
        retry.arm();
        const auto cable=live.cable;
        assert(panel.update(true,live,retry,epoch) && epoch==2*turn+1);
        assert(!panel.update(true,live,retry,epoch) && !retry.ticks);
        auto muted=panel.snapshot(live);
        assert(muted.reset && !muted.irq && !route(muted.port));
        assert(mixed(muted.port)==hub && muted.cable==cable && route(live.port));
        // A fresh HPD interrupt in display sleep cannot restart the stream.
        live.reset=false;
        msg.data[20] |= 0x80;
        ++msg.sequence;
        assert(live.accept(&msg) && live.irq && !panel.snapshot(live).irq);
        if (turn%2) {
            auto detach=msg;
            detach.data[14]=detach.data[20]=0;
            ++detach.sequence;
            assert(live.accept(&detach) && !mixed(live.port) && !route(live.port));
            assert(!live.accept(&msg));
            msg.sequence+=2;
            assert(live.accept(&msg) && route(live.port) && !route(panel.snapshot(live).port));
            if (hub) assert(live.cable!=cable);
        }
        assert(panel.update(false,live,retry,epoch) && epoch==2*turn+2);
        assert(panel.snapshot(live).reset && route(panel.snapshot(live).port) && !live.irq);
    }
}

int main() {
    powerKey();
    hotplug(false);
    hotplug(true);
    puts("PASS docked power-key selection, 200 DP/USB display sleeps, HPD IRQ and replug");
}
