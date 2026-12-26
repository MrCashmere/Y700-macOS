// SPDX-License-Identifier: BSD-2-Clause-Patent
// Landscape convention from chenyuhao0628/legion-y700-gen4-macos, patch 07.
// Stream-local. The board rotation agent reports the built-in panel to
// ErhaiTouchHID, independently of external timing and mirror selection.
#pragma once
#include "TouchRotation.h"

typedef struct {
  uint64_t sampled;
  int rotate180;
} EldenOrientation;

static inline void eldenSampleOrientation(EldenOrientation *view, uint64_t sent, ErhaiIspDenoiseBuf *history)
{
  if (sent % 15u || sent == view->sampled) return;
  view->sampled = sent; // LiveWait and pool retries do not advance sent.
  CFMutableDictionaryRef match = IOServiceMatching("ErhaiTouchHID");
  if (!match) return;
  io_service_t service = IOServiceGetMatchingService(kIOMainPortDefault, match);
  if (!service) return;
  CFTypeRef value = IORegistryEntryCreateCFProperty(service, CFSTR(PAT_PROPERTY), kCFAllocatorDefault, 0);
  IOObjectRelease(service);
  if (!value) return;
  int64_t degrees = -1;
  const int valid = CFGetTypeID(value) == CFNumberGetTypeID() &&
                    !CFNumberIsFloatType((CFNumberRef)value) &&
                    CFNumberGetValue((CFNumberRef)value, kCFNumberSInt64Type, &degrees);
  CFRelease(value);
  // Hold the last landscape decision across missing or transitional values.
  // Until the first such report, keep the original per-sensor mount.
  if (!valid || (degrees != 90 && degrees != 270)) return;
  const int flip = degrees == 90;
  if (view->rotate180 != flip) {
    erhaiIspDenoiseReset(history);
    view->rotate180 = flip;
  }
}
