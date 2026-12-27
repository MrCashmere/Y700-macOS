// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026 chenyuhao0628 and contributors. All rights reserved.
#pragma once
#include <stdint.h>
#include <string.h>
#include "ErhaiBoard.h"

namespace fixture {
static_assert(erhai::imageSize == 253952 + 4096);
// Origin: chenyuhao0628/legion-y700-gen4-macos c02d29f, patch 03, fw_header_host.cpp.
// These two inputs are synthetic. No second version is added to the production digest gate.
inline void le32(uint8_t *image, unsigned pos, uint32_t value) {
    for (unsigned i = 0; i < 4; ++i) image[pos+i] = uint8_t(value >> (8*i));
}
inline void make(uint8_t *image, bool older) {
    for (unsigned i = 0; i < 253952; ++i) image[i] = uint8_t(i*17 + i/251);
    memset(image+253952, 0, 4096);
    le32(image, 0, 0x250); le32(image, 4, 0); le32(image, 8, older ? 0x1f0a7 : 0x1fc2b);
    le32(image, 12, 0x22000); le32(image, 16, 0x100000); le32(image, 20, 0x158bf);
    le32(image, 24, older ? 0xb4fdadf3 : 0xc9bbe411);
    le32(image, 28, older ? 0x2d408d74 : 0x47059e2f);
    memcpy(image+0x100, image, 32);
    le32(image, 0xf0, 0x1158c0); le32(image, 0xf4, 255); le32(image, 0xf8, 0);
    le32(image, 0x1f0, 0x1159c0); le32(image, 0x1f4, 255); le32(image, 0x1f8, 256);
}
}
