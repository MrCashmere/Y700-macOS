// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include "Policy.h"
namespace y700power {
constexpr uint32_t pass = 0xe00002c7u; // kIOReturnUnsupported
constexpr uint32_t idleDisplay = 0x59375044u; // board-local request to ErhaiButtons
constexpr uint8_t power = 1, volume = 6, eject = 8, modifiers = 0x30;
// Same Consumer Control application, button bits and report length. Only the
// three previously unused bits 3,4,5 can produce Control+Shift+Eject.
constexpr uint8_t descriptor[] = {
    0x05,0x0c, 0x09,0x01, 0xa1,0x01, 0x15,0, 0x25,1, 0x75,1,
    0x95,4, 0x09,0x30, 0x09,0xe9, 0x09,0xea, 0x09,0xb8, 0x81,2,
    0x05,7, 0x95,2, 0x09,0xe0, 0x09,0xe1, 0x81,2,
    0x95,2, 0x81,1, 0xc0
};
inline uint32_t decision(uint32_t result, const sm8750policy::Inputs &in, bool enabled) {
    return enabled && result == pass && !in.sleepOn && in.screen == sm8750policy::Screen::on
        ? idleDisplay : result;
}
// The caller always sends the original report upon return. The unmodified
// poll path also retries a failed final release on the next sample.
template<class Send, class Wait>
inline void press(uint8_t report, Send send, Wait wait) {
    if (report != modifiers) { // wake, unknown state or another device key held
        send(uint8_t((report & volume) | power));
        return;
    }
    if (!send(modifiers)) return;
    wait(25);
    if (send(modifiers | eject)) {
        wait(40);
        send(modifiers);
        wait(15);
    }
}
} // namespace y700power
