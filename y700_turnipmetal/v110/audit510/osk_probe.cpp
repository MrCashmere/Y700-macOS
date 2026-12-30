// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Portable host fixture: synthetic HID inventory, no macOS framework or device I/O.
#include "OskPolicy.h"
#include <iostream>
#include <string>
#include <cstdio>
#include <stdexcept>
struct Device {
    char alias;
    bool builtIn;
    unsigned vendor, product;
    const char *transport;
    unsigned page, usage;
};
static const Device devices[] = {
    {'u', false, 0x05ac, 0x024f, "USB", 1, 6},
    {'b', false, 0x3434, 0x0404, "Bluetooth Low Energy", 1, 6},
    {'r', false, 0x22d9, 0x3869, "Serial", 1, 6},
    {'q', false, 0x22d9, 0x3869, "Bluetooth", 1, 6},
    {'v', false, 0x05ac, 0x024f, "Virtual", 1, 6},
    {'i', true, 0x05ac, 0x029c, "Bluetooth", 1, 6},
    {'c', false, 0x1234, 0x5678, "USB", 12, 1}, // composite with consumer-control primary usage
    {'m', false, 0x1234, 0x5679, "USB", 1, 2},
    {'p', false, 0x1234, 0x5680, "Bluetooth Low Energy", 13, 2},
    {'s', false, 0x1234, 0x3869, "Serial", 1, 6},
    {'t', false, 0x22d9, 0x0123, "Serial", 1, 6},
    {'n', false, 0x0000, 0x0000, "", 1, 6}, // unavailable transport property (production string buffer)
    {'z', false, 0x0000, 0x0000, "", 0, 0}  // neither primary usage nor transport reported
};
static const Device &find(char name) {
    for (const auto &d : devices) if (d.alias == name) return d;
    throw std::invalid_argument("unknown fixture device");
}

int main() {
    ErhaiOskPolicy policy[2];
    for (auto &p : policy) erhai_osk_init(&p);
    unsigned instance, reset, cover, enabled, switchControl;
    std::string list;
    while (std::cin >> instance >> reset >> cover >> enabled >> switchControl >> list) {
        if (instance > 1 || reset > 1 || cover > 1 || enabled > 1 || switchControl > 1) return 2;
        auto &p = policy[instance];
        if (reset) erhai_osk_init(&p);
        std::string classified;
        if (list != "-") for (char name : list) {
            const auto &d = find(name);
            if (erhai_osk_is_external_keyboard(d.builtIn, d.vendor, d.product, d.transport, d.page, d.usage))
                classified += name;
        }
        // Each alias represents one distinct synthetic device. This is the inventory seam,
        // not a test of the Objective-C IORegistry collection or registration callbacks.
        const auto d = erhai_osk_evaluate(&p, cover, static_cast<unsigned>(classified.size()), enabled, switchControl);
        const char *action = d.action == ERHAI_OSK_SHOW ? "show" :
                             d.action == ERHAI_OSK_HIDE ? "hide" : "none";
        std::printf("{\"classified\":\"%s\",\"action\":\"%s\",\"has_keyboard\":%d,\"reason\":\"%s\","
                    "\"state\":[%d,%d,%u,%d]}\n",
                    classified.c_str(), action, static_cast<int>(d.hasKeyboard), d.reason,
                    static_cast<int>(p.initialized), static_cast<int>(p.coverAttached), p.externalCount,
                    static_cast<int>(p.lastHasKeyboard));
    }
    return std::cin.eof() ? 0 : 2;
}
