// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// No daemon entry, sysctl backend, live sensors or launchctl calls.
#include "Coordinator.hpp"
#include <cassert>
#include <cerrno>
#include <cstring>
#include <csignal>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#include <vector>
static volatile sig_atomic_t stop = 0;
#include "Legacy.hpp"

struct Fake {
    bool trusted = true, cooperative = true, unlocked = true, same = true;
    bool held = false, running = true, called = false, restarted = false;
    int writes = 0;
    Caps caps = limits[Interactive], returned{};
    bool get(int k, int &v) { v = caps[k]; return true; }
    bool put(int k, int v) {
        assert(held && !running);
        ++writes;
        caps[k] = v;
        return true;
    }
    bool verifiedRunning() { return trusted && running; }
    bool requestStop() {
        called = true;
        if (!cooperative) return false;
        if (unlocked) { running = false; caps = returned; }
        return true;
    }
    bool acquire() { return held = unlocked; }
    bool sameFiles() { return same; }
    void release() { assert(held); held = false; }
    bool resume() { assert(!running && !held && caps == Caps{}); restarted = true; return true; }
    int test(bool external = false) {
        return perf::transfer(*this, *this, [&](auto &control) {
            assert(held && !running && control.initial == Caps{});
            assert(control.apply(limits[Still]));
            if (external) caps[1] = 1209600;
            return 0;
        });
    }
};
struct Battery {
    bool clean = true;
    double load = 13500;
    int64_t cycles = 1, errors = 0, timeouts = 0, ucsi = 0;
};

int main() {
    std::string job = "system/local.y700.power = {\n\tpath = /Library/LaunchDaemons/local.y700.power.plist\n"
        "\tstate = running\n\tprogram = /Library/PrivilegedHelperTools/local.y700.power\n\tpid = 333\n}\n";
    assert(perf::jobPID(job) == 333);
    assert(perf::jobPID(job + "\n\tpid = 4\n") < 0);
    for (const char *word : {"system", "running", "PrivilegedHelperTools", "LaunchDaemons", "333"}) {
        std::string bad = job;
        bad[bad.find(word)] = '!';
        assert(perf::jobPID(bad) < 0);
    }
    for (int fault = 0; fault < 7; ++fault) {
        Fake f;
        if (fault == 0) f.trusted = false;
        if (fault == 1) f.running = false;
        if (fault == 2) f.caps[0] = 999;
        if (fault == 3) f.cooperative = false;
        if (fault == 4) f.unlocked = false;
        if (fault == 5) f.same = false;
        if (fault == 6) f.returned[0] = 1209600;
        assert(f.test() != 0 && !f.held && !f.restarted && !f.writes);
        if (fault < 3) assert(!f.called);
    }
    Fake ok, change;
    assert(ok.test() == 0 && ok.writes == 6 && ok.caps == Caps{} && ok.restarted);
    assert(change.test(true) == 5 && !change.restarted && !change.held &&
           change.caps == Caps({0,1209600,0}));
    puts("PASS verified legacy job, failed handoff, lock timeout, exclusive writer, restore, outside changes");
    perf::Governor g;
    Battery m;
    soc::Sample s{{12.5,2,20,63,58,36},20};
    int t = 0;
    auto tick = [&](){
        m.cycles = t / 5 + 1;
        return g.next(s, m, t++);
    };
    for (int i = 0; i < 6; ++i) tick();
    assert(tick().mode == soc::Ready);
    s.peak = 95;
    assert(tick().mode == soc::BurstCpu && tick().mode == soc::BurstCpu);
    assert(tick().mode == soc::Serial);
    s.screen = false;
    assert(tick().mode == soc::Baseline);
    s.screen = true;
    s.peak = -1;
    assert(tick().candidate == limits[Still]);
    s.peak = 95;
    t += 20;
    assert(tick().candidate == limits[Still]);
    m.load = 20000;
    s.r.cpu = s.r.gpu = 97;
    for (int i = 0; i < 24; ++i) tick();
    assert(tick().candidate == limits[LongBoth]);
    m.clean = false;
    assert(tick().candidate == limits[Sustained]);
    s.r.skin = 50;
    assert(tick().candidate == limits[Hot]);
    s.r.cpuC = -1;
    assert(!tick().usable);
    puts("PASS V2/P1 activation, single-core burst duration, idle, missing cores, sleep, thermal and supply fallback");
}
