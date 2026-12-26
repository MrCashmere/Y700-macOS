// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026 chenyuhao0628 and contributors.
#pragma once
// Private V5 extension shared by the TM03 panel caller and receiver.
// A full frame may also redraw the glyph at an unchanged address.
static_assert(kSm8750DpuFlipVersion == 5 && sizeof(Sm8750DpuFlipRequest) == 216);
static_assert(kSm8750DpuCursorKeep == 0 && kSm8750DpuCursorHide == 1 && kSm8750DpuCursorShow == 2);
constexpr uint32_t kSm8750DpuCursorShowDirty = 3;
