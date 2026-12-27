<!-- SPDX-License-Identifier: BSD-2-Clause-Patent -->
# TB322FC Wi-Fi TX copy experiment

Run `python3 -B y700_perf/wifi/test.py` with Python 3.11+ and clang++. The test
generates the board header and builds a temporary ASan + UBSan executable.
It opens no network interface and makes no changes to the driver or boot image.

The control uses `offerFrame` and `sm8750_wifi_net_send_mbuf` from
[Sm8750Wifi.cpp](../../y700-macos/drivers/soc/wifi/Sm8750Wifi/Sm8750Wifi.cpp).
Both versions use the real user gate, classifier and queue. The candidate
borrows a read-only view of the first 14–22 bytes during classification when
the first segment covers the entire header. A split header or missing view
uses the original copy. The queue still takes its own copy of every accepted
frame before returning to the caller.

The fixture counts calls to `mbuf_copydata` and bytes successfully copied.
It checks every split for selected frame sizes, truncated chains, EAPOL
filtering, checksum flags, ring pressure and retry. A contiguous 1500-byte TX
uses one call and 1500 copied bytes versus two calls and 1522 bytes in the
control. These counts cover this API boundary only. The mbufs, locks and
wakeups are simulated. RX remains unchanged.

Before considering integration, confirm availability of the mbuf accessors
in the target kernel and verify ownership across stalls and link changes.
Compare throughput, CPU usage, drops, stalls, retransmits, temperature and
power for sustained TX and RX on the same tablet, AP, channel and load.
No device performance claim follows from this host test.

## Station power save

`python3 -B y700_perf/wifi/test_dtim.py` exercises the driver source in this
checkout. It takes the level check from the join worker, runs the station
turn with the RX data callbacks removed and follows shutdown through the
first TX stop. The fixture withdraws authorization during request handling,
interrupts each step of the WMI sequence, and starts a new association. It
checks actual command bytes and distinguishes a queued mode from a hardware
acknowledgment. It does not drive a radio or run full link teardown.

The existing combined build still takes Wi-Fi from the original object
archive. This test does not show that the booted driver sends these commands.
