// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "Sensors.hpp"
#include "Coordinator.hpp"
#include "Legacy.hpp"
#include <SystemConfiguration/SystemConfiguration.h>
#include <os/log.h>

static uid_t loggedIn() {
    uid_t uid = 0;
    auto name = SCDynamicStoreCopyConsoleUser(nullptr, &uid, nullptr);
    if (!name) return 0;
    const bool human = uid >= 501 && uid != uid_t(-1) &&
        !CFEqual(name, CFSTR("loginwindow")) && !CFEqual(name, CFSTR("_mbsetupuser"));
    CFRelease(name);
    return human ? uid : 0;
}
static bool waitForDesktop() {
    uid_t previous = 0;
    int consecutive = 0;
    while (!stop) {
        sleep(5);
        uid_t current = loggedIn();
        if (current && current == previous && board()) {
            if (++consecutive >= 6) return true;
        } else consecutive = 0;
        previous = current;
    }
    return false;
}
struct Sensors {
    Services hw;
    Load load;
    soc::Cores cores;
    soc::Sample sample;
    std::array<int64_t,2> ceiling{};
    bool read() {
        sample = {};
        load.read(sample.r);
        sample.peak = peakLoad(load, cores);
        sample.r.idle = idleSeconds(hw.hid);
        return governor() && readThermals(hw.th, sample, ceiling);
    }
    bool preflight() {
        if (!hw.th || !hw.hid || !hw.er || !hw.bat || !read()) return false;
        sleep(1);
        return !stop && read() && sample.valid() && ceiling[0] > 0 && ceiling[1] > 0 &&
               loggedIn() && board();
    }
};
static int run(Sensors &sensors, perf::Legacy &old, Controller<Sys> &ctl) {
    perf::Governor scheduler;
    os_log(OS_LOG_DEFAULT, "Y700 perf: acquired controller, V2 + P1");
    soc::Mode last = soc::Baseline;
    while (!stop) {
        if (!old.sameFiles() || !sensors.read()) return 7;
        auto &s = sensors.sample;
        auto &p = scheduler.policy;
        // Preserve V2's load monitoring even with the screen off. When
        // completely idle, skip the additional registry snapshots.
        const bool needPower = s.r.cpu >= 62 || s.r.gpu >= 62 || p.ref.cpuHold.on ||
            p.ref.gpuHold.on || (s.screen && !s.cooling && !s.lowPower &&
            (s.r.idle < 30 || s.peak >= 55 || s.r.cpu >= 32 || s.r.gpu >= 45 ||
             p.cpu || p.gpu || p.one));
        Power meter;
        if (needPower) meter = Power(sensors.hw.er, sensors.hw.bat);
        auto target = scheduler.next(s, meter, now());
        if (!target.usable || !scheduler.feedback.consistent(ctl.last, ctl.changed, sensors.ceiling))
            return 8;
        if (stop) break;
        if (!ctl.apply(target.candidate)) return 9;
        if (target.mode != last) {
            os_log_debug(OS_LOG_DEFAULT, "Y700 perf: %{public}s", soc::modeName[target.mode]);
            last = target.mode;
        }
        if (!stop) sleep(1);
    }
    return 0;
}
int main(int argc, char **argv) {
    if (argc != 2 || strcmp(argv[1], "--daemon") || geteuid() != 0 || getppid() != 1 ||
        strcmp(argv[0], "/opt/erhai/libexec/y700-perf")) return 1;
    for (int sig : {SIGINT,SIGTERM,SIGHUP,SIGPIPE,SIGQUIT}) signal(sig,interrupt);
    if (!waitForDesktop()) return 0;
    Sensors sensors;
    if (!sensors.preflight()) {
        os_log(OS_LOG_DEFAULT, "Y700 perf: preflight unavailable, retaining original controller");
        return 1;
    }
    perf::Legacy old;
    Sys sys;
    int rc = perf::transfer(old, sys, [&](Controller<Sys> &ctl) {
        return stop || !sensors.preflight() ? 7 : run(sensors, old, ctl);
    });
    os_log(OS_LOG_DEFAULT, "Y700 perf: exit %{public}d", rc);
    return rc;
}
