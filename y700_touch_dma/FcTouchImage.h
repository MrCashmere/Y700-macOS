// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026 chenyuhao0628 and contributors. All rights reserved.
// Origin: chenyuhao0628/legion-y700-gen4-macos@c02d29fce2dfae190cf8930d64e7f3f44a175d84
// patches/v0.17.0-elden/03-touch-pen-vkbd.patch, Nt36536FwHeader.h.
// The FC Project carries a pinned raw image and 4 KiB of zero padding.
// This parser describes its layout only. It never authorizes a file.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "ErhaiBoard.h"

namespace y7source {
struct FirmwarePart {
    uint32_t addr, offset, size, crc;
};

static inline bool firmwareParts(const uint8_t *data, size_t bytes, FirmwarePart (&out)[4]) {
    constexpr uint32_t rawBytes = 253952;
    static_assert(erhai::imageSize == rawBytes + 4096);
    if (!data || bytes != erhai::imageSize) return false;
    for (size_t i = rawBytes; i < bytes; ++i)
        if (data[i]) return false;
    for (unsigned i = 0; i < 32; ++i)
        if (data[i] != data[0x100+i]) return false;

    auto word = [data](unsigned offset) {
        const auto *p = data + offset;
        return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
    };
    // The header stores inclusive last-byte indices. Check them before
    // adding one. Neither the duplicate header nor file padding is code.
    // Patch 03 at c02d29f, lines 4379 and 4381, requires both sizes
    // >= 0x1000, hence an inclusive final index of at least 0xfff.
    const uint32_t code = word(0), table = word(12);
    const uint32_t codeLast = word(8), tableLast = word(20);
    if (code != 0x250 || table != 0x22000 || word(4) != 0 || word(16) != 0x100000 ||
        codeLast >= table-code || tableLast >= rawBytes-table ||
        codeLast < 0xfff || tableLast < 0xfff || !word(24) || !word(28)) return false;

    // Both 256-byte INFO blocks follow DLM in SRAM. The fixed start and
    // raw payload bound keep all destinations within the 23-bit SPI page format.
    const uint32_t end = word(16) + tableLast + 1;
    if (word(0xf0) != end || word(0xf4) != 255 || word(0xf8) != 0 ||
        word(0x1f0) != end + 256 || word(0x1f4) != 255 || word(0x1f8) != 256) return false;

    out[0] = {0, code, codeLast+1, word(24)};
    out[1] = {word(16), table, tableLast+1, word(28)};
    out[2] = {end, 0, 256, 0};
    out[3] = {end+256, 256, 256, 0};
    return true;
}

static inline bool validFirmwareLayout(const void *data) {
    FirmwarePart parts[4];
    return firmwareParts(static_cast<const uint8_t *>(data), erhai::imageSize, parts);
}
}
