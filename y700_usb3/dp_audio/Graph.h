// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "AudioSequence.h"
#include "Sm8750Gpr.h"

namespace y700dpa {
constexpr unsigned frames=480, channels=2, slots=16, depth=4;
constexpr unsigned periodBytes=frames*channels*sizeof(int16_t);
constexpr unsigned mapBytes=(slots*periodBytes+4095u)&~4095u;
// Hardware.h and PcmDma.cpp reserve 128 KiB of IOVA for the audio owner.
// Only the lower 64 KiB is playback. Never map the capture half.
constexpr uint32_t pcmIova=0x40000000, playbackBytes=64*1024;
static_assert(mapBytes<=playbackBytes);
constexpr uint32_t deviceGraph=0xb0000093, dpInput=0x434a, dpLogger=0x434b, dpSink=0x434d;
struct Buffer {
    int16_t *cpu=nullptr;
    uint64_t iova=0;
    unsigned size=0;
};
struct Packet { uint8_t data[GPR_MAX_PACKET]; };
struct Graph {
    ArSeq seq{};
    uint64_t address=0;
    bool init(const Buffer &,uint32_t token);
    bool aboutToStartDevice() const;
};
} // namespace y700dpa
