// SPDX-License-Identifier: BSD-2-Clause-Patent
// FC telemetry contract, adapted independently from the ordinary telemetry
// corrections in S130 f6918b2d13c7 and f8e858198391. No cooling policy changes.
#pragma once
#include <stdint.h>
namespace y700telemetry {
constexpr int Missing = -2049; // outside signed twelve-bit TSENS range
constexpr uint32_t ValidBit = uint32_t(1) << 21;
constexpr int decode(uint32_t raw) {
    const unsigned bits = raw & 0xfffu;
    return bits >= 2048 ? int(bits) - 4096 : int(bits);
}

// Exactly the existing TSENS retry rule, with the MMIO reader injected.
// Select first VALID, otherwise adjacent matching 12-bit samples.
template<class Read> int readTsens(Read read) {
    uint32_t samples[3]{};
    for (unsigned i = 0; i < 3; ++i) {
        samples[i] = read();
        if (samples[i] & ValidBit) return decode(samples[i]);
    }
    if ((samples[0] & 0xfffu) == (samples[1] & 0xfffu)) return decode(samples[1]);
    if ((samples[1] & 0xfffu) == (samples[2] & 0xfffu)) return decode(samples[2]);
    return Missing;
}

struct PollReadings {
    int domain[3] = {Missing, Missing, Missing};
    void accept(unsigned d, unsigned sensor, unsigned passiveLast, int sample) {
        if (d < 3 && sensor >= 1 && sensor <= passiveLast && sample >= -2048 &&
                sample <= 2047 && sample > domain[d])
            domain[d] = sample;
    }
    int cpuPeak() const {
        // A partial reading may be useful for the individual cluster, but
        // cannot identify the hottest CPU across both clusters.
        if (domain[0] == Missing || domain[1] == Missing) return Missing;
        return domain[0] > domain[1] ? domain[0] : domain[1];
    }
    template<class Sink> static void publish(Sink &sink, const char *name, int v) {
        if (v == Missing) sink.removeProperty(name);
        else sink.setProperty(name, uint64_t(uint32_t(v)), 32);
    }
    template<class Sink> void publishDomains(Sink &sink) const {
        publish(sink, "cpu0-temp-deci-c", domain[0]);
        publish(sink, "cpu1-temp-deci-c", domain[1]);
        publish(sink, "gpu-temp-deci-c", domain[2]);
    }
};

struct LevelReading {
    int current = -1, status = 0;
    unsigned target = 0;
};
// Caller provides one domain's real fast-channel guard. A slow SCMI read
// can sleep; never hold the IRQ-disabling guard across it. Fallback reads
// have no atomic firmware/request snapshot guarantee.
template<class Guard, class Fast, class Slow, class Target>
LevelReading readLevels(bool fastRead, bool hasGuard, bool fastTarget, unsigned ceiling,
                       Guard guard, Fast fast, Slow slow, Target target) {
    LevelReading out{-1, 0, ceiling};
    if (fastRead) {
        if (!hasGuard) { out.status = -2; return out; }
        guard([&] {
            if (!fast(out.current)) out.status = -2;
            if (fastTarget) out.target = target();
        });
    } else {
        out.status = slow(out.current);
        if (!out.status && out.current < 0) out.status = -2;
        if (fastTarget) out.target = target();
    }
    return out;
}
}
