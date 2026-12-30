// SPDX-License-Identifier: BSD-2-Clause-Patent
// Based on the volume-key gesture and acknowledgement policy of
// yzddmr6/onepluspad-2pro-macos eab7b85. FC's mechanical order is not inferred
// from the PMIC bit map; an explicit board calibration is required.
#pragma once
#include <stdint.h>
#include "HidReports.h"
namespace erhaibuttons {
struct VolumeDirection {
  static constexpr uint8_t both = kKeyVolumeUp | kKeyVolumeDown;
  // 0 preserves historical fixed logical keys (no service/property lookup).
  // Nonzero must select exactly the two adjacent turns whose keys are inverted.
  static constexpr bool validMask(uint8_t m) {return m==0 || m==3 || m==6 || m==12 || m==9;}
  uint8_t swapMask = 0;
  bool swapped = false;
  uint8_t releasePending = 0;

  constexpr uint8_t usages(uint8_t volume) const {
    return swapped && volume && volume != both ? uint8_t(volume ^ both) : volume;
  }

  template<class Rotation>
  uint8_t map(uint8_t down, uint8_t previous, uint8_t sent, Rotation rotation) {
    if (!validMask(swapMask) || !swapMask) return down;
    const auto volume=uint8_t(down & both);
    // Preserve a held key's mapping and all overlapping chords through turns.
    // Only a wholly new group of volume presses can adopt a new orientation.
    if (volume && !(volume & previous)) {
      const uint64_t degrees=rotation();
      if (degrees==0 || degrees==90 || degrees==180 || degrees==270)
        swapped=(swapMask & (1u << (degrees/90)))!=0;
    }
    // HID reports can fail; don't reuse the same logical usage for a new
    // physical press while its former key-up hasn't been acknowledged.
    releasePending=uint8_t((releasePending | usages(volume & ~previous)) & sent);
    return uint8_t((down & ~both) | (usages(volume) & ~releasePending));
  }
};
}
