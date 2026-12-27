/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "Nt36536Report.h"

int main(void)
{
    uint8_t frame[120] = {0};
    const uint8_t prefix[] = {0xfe, 0xfd, 0xfe, 0xfd, 0xfe, 0xfd};
    assert(!nt36536_watchdog_report(NULL, 65) && !nt36536_touch_checksum_ok(NULL, 120));
    assert(!nt36536_watchdog_report(prefix, sizeof(prefix)) && !nt36536_touch_checksum_ok(prefix, sizeof(prefix)));
    for (unsigned n = 0; n <= 121; ++n) {
        const int complete = n == 65 || n == 120;
        assert(nt36536_touch_checksum_ok(frame, n) == complete);
        memset(frame, 0xfd, 6);
        assert(nt36536_watchdog_report(frame, n) == complete);
        memset(frame, 0, 6);
    }
    for (unsigned with_pen = 0; with_pen < 2; ++with_pen) {
        const unsigned n = with_pen ? 120 : 65;
        for (unsigned bits = 0; bits < 64; ++bits) {
            for (unsigned i = 0; i < 6; ++i) frame[i] = (bits & (1u << i)) ? 0xfd : 0xfe;
            assert(nt36536_watchdog_report(frame, n));
            for (unsigned i = 0; i < 6; ++i) {
                frame[i] ^= 4;
                assert(!nt36536_watchdog_report(frame, n));
                frame[i] ^= 4;
            }
        }
        memset(frame, 0, sizeof(frame));
        frame[0] = 0xff;
        frame[64] = 1;
        assert(nt36536_touch_checksum_ok(frame, n));
        for (unsigned i = 0; i < n; ++i) {
            frame[i] ^= 1;
            assert(nt36536_touch_checksum_ok(frame, n) == (i >= 65));
            frame[i] ^= 1;
        }
    }
    puts("PASS NT36536 report lengths, all watchdog prefixes and checksum boundaries");
    return 0;
}
