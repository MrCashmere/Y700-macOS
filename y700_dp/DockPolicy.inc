// SPDX-License-Identifier: BSD-2-Clause-Patent
// Only in the experimental TurnipMetal power-key glue. See DockSleep.h.
#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#include <libkern/c++/OSString.h>
#include <libkern/c++/OSBoolean.h>
#include "DockSleep.h"

namespace {
bool dockProperty(const char *service, const char *key, const char *role) {
    auto *match = IOService::serviceMatching(service);
    if (!match) return false;
    auto *owner = IOService::copyMatchingService(match);
    match->release();
    if (!owner) return false;
    auto *value = owner->copyProperty(key);
    owner->release();
    auto *name = OSDynamicCast(OSString,value);
    const bool active = role ? name && name->isEqualTo(role) : value == kOSBooleanTrue;
    OSSafeReleaseNULL(value);
    return active;
}
bool docked() {
    return dockProperty("Sm8750UsbHost","sm8750-usbhost-role","host") ||
           dockProperty("Sm8750UsbHost","Y700HostSleepGuard",nullptr) ||
           dockProperty("Sm8750Dp","Y700DPSleepGuard",nullptr);
}
}
