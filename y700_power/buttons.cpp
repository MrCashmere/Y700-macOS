// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "power.h"
using namespace y700power;
extern "C" void *buffer(const void *, unsigned long, unsigned, bool)
    __asm__("__ZN24IOBufferMemoryDescriptor9withBytesEPKvmjb");
extern "C" void sendReport(void *, uint8_t) __asm__("__ZN12ErhaiButtons4sendEh");
extern "C" void IOSleep(unsigned);
extern "C" void IOLog(const char *, ...);
extern "C" void *y700_buttons_descriptor() {
    return buffer(descriptor, sizeof(descriptor), 0, false);
}
extern "C" unsigned y700_power_mode(const char *, uint32_t result) {
    return result == idleDisplay ? modifiers : power;
}
extern "C" void y700_power_press(void *self, uint8_t report) {
    IOLog("Y700Power: short press: %s\n", report == modifiers ? "display sleep" : "power passthrough");
    press(report, [self](uint8_t keys) {
        sendReport(self, keys);
        // send() updates fSent only after handleReport succeeded.
        return static_cast<const uint8_t *>(self)[0xb1] == keys;
    }, [](unsigned ms) { IOSleep(ms); });
}
