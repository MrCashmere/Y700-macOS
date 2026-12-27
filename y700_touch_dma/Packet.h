// SPDX-License-Identifier: BSD-2-Clause-Patent
// The Y700 panel is unrotated at the SPI/HID boundary, including on a dock.
#pragma once
#include "Nt36536Report.h"
#include "Route.h"
#include "TouchBoard.h"
namespace y7source {
static_assert(Y7_PANEL_W == erhaitouchboard::panel_width && Y7_PANEL_H == erhaitouchboard::panel_height);
inline void report(void *self, const uint8_t (&frame)[NT36536_FRAME_BYTES], bool wide) {
    y7::Finger pts[10]{};
    // Keep the low three status bits through the checksum-validated path.
    // UP (3) is absent from the active set, just like an omitted slot.
    constexpr unsigned down = 1, move = 2, up = 3;
    unsigned notUp = 0;
    unsigned count = 0, mask = 0, seen = 0, duplicate = 0, downs = 0, moves = 0;
    for (unsigned slot = 0; slot < 10; ++slot) {
        const auto *p = frame + 6 * slot;
        unsigned id = p[0] >> 3, status = p[0] & 7;
        if (!id || id > 10) continue;
        const unsigned bit = 1u << id; // same index as y7::Router::seen
        duplicate |= seen & bit;
        seen |= bit;
        // Out-of-range coordinates and reserved events cannot prove lift.
        // Record every slot before filtering, including a conflict with UP.
        if (status != up) notUp |= bit;
        if ((status != down && status != move) || (mask & bit)) continue;
        int x = wide ? ((p[1] << 8) | p[2]) / 10 : (p[1] << 4) | (p[3] >> 4);
        int y = wide ? ((p[3] << 8) | p[4]) / 10 : (p[2] << 4) | (p[3] & 15);
        if (x >= Y7_PANEL_W || y >= Y7_PANEL_H) continue;
        mask |= bit;
        if (status == down) downs |= bit;
        else moves |= bit;
        pts[count++] = {uint8_t(id), 0, x, y};
    }
    // Conflicting slots are never evidence of a release and re-entry.
    y7_contacts(self, pts, count, downs & ~duplicate, moves & ~duplicate, notUp & ~mask);
}
}
