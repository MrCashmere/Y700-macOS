// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Drive the production staged FcTelemetry.h (no target IO, only host fakes).
#include "FcTelemetry.h"
#include "Scmi.h"
#include <iostream>
#include <map>
#include <string>
#include <stdexcept>
#include <vector>
using namespace y700telemetry;
namespace scmi = sm8750thermal::scmi;
struct Registry {
    std::map<std::string, uint64_t> props;
    void setProperty(const char *key, uint64_t value, unsigned width) {
        if (width != 32) throw std::runtime_error("bad property width");
        props[key] = value;
    }
    void removeProperty(const char *key) { props.erase(key); }
};
int main() {
    std::string type;
    while (std::cin >> type) {
        unsigned round;
        std::cin >> round;
        std::cout << round << ' ';
        if (type == "raw") {
            uint32_t words[3];
            for (auto &v : words) std::cin >> v;
            unsigned called = 0;
            int observed = readTsens([&]{ if(called >= 3) throw std::runtime_error("fourth retry"); return words[called++]; });
            std::cout << observed << ' ' << called;
        } else if (type == "poll") {
            unsigned count;
            std::cin >> count;
            Registry registry;
            registry.props["thermal-state"] = 2; // unrelated property must survive
            for (unsigned tick = 0; tick < 2; ++tick) {
                PollReadings r;
                for (unsigned i = 0; i < count; ++i) {
                    unsigned domain, sensor;
                    int temp;
                    std::cin >> domain >> sensor >> temp;
                    r.accept(domain, sensor, domain < 4 ? erhai::tsens[domain].passiveLast : 0, temp);
                }
                r.publishDomains(registry);
                PollReadings::publish(registry, "hottest-cpu-deci-c", r.cpuPeak());
                for (auto *key : {"cpu0-temp-deci-c", "cpu1-temp-deci-c", "gpu-temp-deci-c", "hottest-cpu-deci-c"}) {
                    const auto it = registry.props.find(key);
                    if(it == registry.props.end()) std::cout << "missing ";
                    else std::cout << it->second << ' ';
                }
                std::cout << registry.props.at("thermal-state") << ' ' << registry.props.size() << ' ';
            }
        } else if (type == "level") {
            unsigned kind, req, fwLevel, ceiling;
            int slowLevel, slowStatus;
            std::cin >> kind >> req >> fwLevel >> ceiling >> slowLevel >> slowStatus;
            scmi::Domain domain{};
            domain.count = 16;
            for (unsigned i = 0; i < domain.count; ++i) {
                domain.levels[i].key = 100 + i * 7; // deliberately not an OPP index
                domain.levels[i].khz = 100000 + i * 170000;
            }
            uint32_t firmwareKey = fwLevel < domain.count ? domain.levels[fwLevel].key : 99999;
            scmi::FastChannel get{};
            get.chan = &firmwareKey;
            bool activeGuard = false, deferred = false;
            unsigned guardCalls = 0, getCalls = 0, slowCalls = 0, targetCalls = 0, targetInGuard = 0;
            unsigned softwareTarget = req; // pending scheduler publication
            auto scheduler = [&] {
                if (activeGuard) deferred = true;
                else softwareTarget = (req + 1) % domain.count;
            };
            const bool fast = kind <= 4 || kind >= 10;
            const bool hasGuard = kind != 10 && kind != 11;
            const bool useTarget = kind != 4 && kind != 8 && kind != 11;
            const auto r = readLevels(fast, hasGuard, useTarget, ceiling,
                [&](auto sample) {
                    if (activeGuard) throw std::runtime_error("recursive guard");
                    ++guardCalls;
                    activeGuard = true;
                    sample();
                    activeGuard = false;
                    if (deferred) scheduler();
                },
                [&](int &index) {
                    ++getCalls;
                    bool valid = scmi::fastLevelGet(get, domain, index);
                    scheduler(); // attempt publication BETWEEN the two reads
                    return valid;
                },
                [&](int &index) {
                    if (activeGuard) throw std::runtime_error("blocking SCMI under IRQ-disabled guard");
                    ++slowCalls;
                    index = slowLevel;
                    scheduler();
                    return slowStatus;
                },
                [&] {
                    ++targetCalls;
                    if (activeGuard) ++targetInGuard;
                    return softwareTarget;
                });
            std::cout << r.current << ' ' << r.status << ' ' << r.target << ' ' << guardCalls << ' ' << getCalls << ' '
                      << slowCalls << ' ' << targetCalls << ' ' << targetInGuard << ' ' << softwareTarget;
        } else throw std::runtime_error("unknown probe");
        if(!std::cin) throw std::runtime_error("bad input");
        std::cout << '\n';
    }
}
