// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Offline arithmetic for a potential RGB8 SST path. No register values, resource
// acquisition, memory mapping or mode publication. All observations must belong
// to the current sink and to a single idle, powered DPU snapshot.
#pragma once
#include <DpExt.h>
#include <DpLinkTrain.h>

namespace y700dp::split {
using namespace sm8750dp;

// Planning limits only. A wider output needs a verified merger route even
// when the trained DP link has sufficient payload.
constexpr unsigned singleWidth = 2560, maxWidth = 4096, maxHeight = 2160;
constexpr unsigned mixers(unsigned width) {
    return !width || width > maxWidth ? 0 : width <= singleWidth ? 1 : 2;
}
// Logical resources, not hardware bit positions. Merge45 means a confirmed
// PP4+PP5 -> MERGE_3D -> INTF0 route. No merger index is assumed.
enum Resource : unsigned {
    Ctl1 = 1, Intf0 = 2, Dma0 = 4, Dma1 = 8, Lm4 = 16, Lm5 = 32,
    Pp4 = 64, Pp5 = 128, Merge45 = 256
};
constexpr unsigned required = Ctl1 | Intf0 | Dma0 | Dma1 | Lm4 | Lm5 | Pp4 | Pp5 | Merge45;

// DpuSmmu.h kIdentityBase..kIdentityEnd and kGuardPages * 4096.
// The identity range is an address check, never evidence of RAM ownership.
constexpr uint64_t identityStart = 1ull << 31, identityEnd = 1ull << 32;
constexpr uint64_t page = 16384, guard = page;
struct Range { uint64_t base, bytes; };
struct Store {
    Range allocation;
    uint64_t contiguousBytes; // verified physical prefix from allocation.base
    bool exclusivePinned;     // owned through DP quiescence, including PM and revert
    bool coherent;            // proven WC or explicit cache-clean protocol
    bool guardZeroed;
};
struct Snapshot {
    uint64_t sinkGeneration, edidGeneration;
    bool trainedSst, poweredAndIdle, faultFree, identityLive, exclusionsComplete;
    unsigned verified, occupied; // required resources checked against all active paths
    uint32_t pixelLimitKhz;
    uint64_t spareReadBytesPerSec; // already net of internal display and other clients
    Store stores[2];
    const Range *excluded; // all reserved and in-flight ranges, in addition to splash
    size_t count;
};
struct Half {
    unsigned dma, lm, pp, x, width;
    uint64_t first[2], last[2]; // inclusive visible byte addresses in A, B
};
struct Plan {
    DpMsaTu stream;
    unsigned resources, pitch;
    uint64_t frameBytes, storeBytes, rgbKbps, activeReadBytesPerSec, peakReadBytesPerSec;
    Half half[2];
};
enum class Result {
    Candidate, Stale, BadEdid, NotAdvertised, SingleMixer, Geometry, Link,
    State, ResourceBusy, Budget, UnprovenMemory, InvalidRange, Overlap
};

constexpr bool sameRaster(const DpTiming &a, const DpTiming &b) {
    return a.pixelKhz == b.pixelKhz && a.hActive == b.hActive && a.hBlank == b.hBlank &&
           a.hSyncOffset == b.hSyncOffset && a.hSyncWidth == b.hSyncWidth &&
           a.vActive == b.vActive && a.vBlank == b.vBlank &&
           a.vSyncOffset == b.vSyncOffset && a.vSyncWidth == b.vSyncWidth &&
           a.hSyncPositive == b.hSyncPositive && a.vSyncPositive == b.vSyncPositive &&
           a.separateSync == b.separateSync && a.interlaced == b.interlaced;
}
constexpr bool overlaps(Range a, Range b) {
    return a.base <= b.base ? b.base - a.base < a.bytes : a.base - b.base < b.bytes;
}
inline Result validateStores(const Snapshot &s, uint64_t need) {
    if (!s.exclusionsComplete || !s.count || !s.excluded) return Result::UnprovenMemory;
    constexpr Range splash{erhaidpext::kBase, erhaidpext::kEnd - erhaidpext::kBase};
    for (const auto &store : s.stores) {
        const auto a = store.allocation;
        if (!store.exclusivePinned || !store.coherent || !store.guardZeroed ||
            store.contiguousBytes < need || store.contiguousBytes > a.bytes)
            return Result::UnprovenMemory;
        if (a.base < identityStart || a.base >= identityEnd || a.bytes > identityEnd - a.base ||
            (a.base | a.bytes) % page) return Result::InvalidRange;
        if (overlaps(a, splash)) return Result::Overlap;
        for (size_t i = 0; i < s.count; ++i) {
            const auto r = s.excluded[i];
            if (!r.bytes || r.bytes > UINT64_MAX - r.base) return Result::InvalidRange;
            if (overlaps(a, r)) return Result::Overlap;
        }
    }
    return overlaps(s.stores[0].allocation, s.stores[1].allocation) ?
           Result::Overlap : Result::Candidate;
}

// Reparse the complete wire EDID, before the 1080p policy filter. No VIC
// synthesis, approximate refresh match, cached mode or non-RGB fallback.
inline Result preflight(const uint8_t *bytes, size_t size, const DpTiming &t,
                        DpLink link, const Snapshot &s, Plan &out) {
    out = {};
    if (!s.sinkGeneration || s.edidGeneration != s.sinkGeneration) return Result::Stale;
    EdidInfo edid{};
    if (parseEdid(bytes, size, edid) != EdidStatus::Ok || !(bytes[20] & 0x80) ||
        edid.tile.multiTile()) return Result::BadEdid;
    bool found = false;
    for (size_t i = 0; i < edid.modeCount; ++i)
        if (edid.modes[i].rgb && sameRaster(edid.modes[i].timing, t)) found = true;
    if (!found) return Result::NotAdvertised;
    if (mixers(t.hActive) == 1) return Result::SingleMixer;
    // Both halves need 64-byte-aligned row starts and the same full-frame
    // pitch. Limit this model to progressive modes through 4K60.
    if (!validDpTiming(t) || t.interlaced || !t.separateSync || mixers(t.hActive) != 2 ||
        t.vActive > maxHeight || t.hActive % 32 || !t.hSyncOffset || !t.vSyncOffset ||
        t.hSyncOffset + t.hSyncWidth >= t.hBlank || t.vSyncOffset + t.vSyncWidth >= t.vBlank ||
        t.pixelKhz > 594000) return Result::Geometry;
    const uint64_t pixels = uint64_t(t.hActive + t.hBlank) * (t.vActive + t.vBlank);
    const uint64_t clock = uint64_t(t.pixelKhz) * 1000;
    if (clock > pixels * 60) return Result::Geometry;
    Plan p{};
    if (!s.trainedSst || (link.lanes != 2 && link.lanes != 4) ||
        link.rateKhz > kSm8750DpMaxRateKhz || !computeDpMsaTu(t, link, p.stream))
        return Result::Link;
    if (!s.poweredAndIdle || !s.faultFree || !s.identityLive) return Result::State;
    if ((s.verified & required) != required || (s.occupied & required))
        return Result::ResourceBusy;
    p.resources = required;
    p.pitch = t.hActive * 4;
    p.frameBytes = uint64_t(p.pitch) * t.vActive;
    p.storeBytes = (p.frameBytes + page - 1) / page * page + guard;
    p.rgbKbps = uint64_t(t.pixelKhz) * kDpRgb8BitsPerPixel;
    p.activeReadBytesPerSec = (p.frameBytes * clock + pixels - 1) / pixels;
    p.peakReadBytesPerSec = clock * 4; // BGRA DPU reads only, excludes CPU copies
    if (t.pixelKhz > s.pixelLimitKhz || p.peakReadBytesPerSec > s.spareReadBytesPerSec)
        return Result::Budget;
    const auto memory = validateStores(s, p.storeBytes);
    if (memory != Result::Candidate) return memory;
    const unsigned halfWidth = t.hActive / 2;
    for (unsigned i = 0; i < 2; ++i) {
        auto &h = p.half[i];
        h = {i, 4 + i, 4 + i, i * halfWidth, halfWidth, {}, {}};
        for (unsigned frame = 0; frame < 2; ++frame) {
            const auto base = s.stores[frame].allocation.base;
            h.first[frame] = base + h.x * 4;
            h.last[frame] = h.first[frame] + uint64_t(t.vActive - 1) * p.pitch + h.width * 4 - 1;
            if (h.last[frame] >= base + p.frameBytes) return Result::InvalidRange;
        }
    }
    out = p;
    return Result::Candidate;
}
} // namespace y700dp::split
