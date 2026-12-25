// SPDX-License-Identifier: BSD-2-Clause-Patent
// Host-only mbuf chains. Keep the driver classifier, queue and send path intact.
#include "WifiNet.h"
#include "WifiUserControl.h"
#include <algorithm>
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace sm8750wifi;
using Bytes = std::vector<uint8_t>;

struct __mbuf {
    Bytes first, rest;
    bool view;
    unsigned calls = 0, bytes = 0;

    // Unaligned start and distinct allocations expose any first-segment overread.
    __mbuf(const Bytes &frame, unsigned split, bool available) : first(1), view(available) {
        assert(split <= frame.size());
        first.insert(first.end(), frame.begin(), frame.begin() + split);
        rest.assign(frame.begin() + split, frame.end());
    }
};
using mbuf_t = __mbuf *;
size_t mbuf_len(mbuf_t m) { return m->first.size() - 1; }
void *mbuf_data(mbuf_t m) { return m->view ? m->first.data() + 1 : nullptr; }

int mbuf_copydata(mbuf_t m, size_t offset, size_t n, void *dest) {
    assert(offset == 0 && dest);
    ++m->calls;
    if (n > mbuf_len(m) + m->rest.size()) return EINVAL;
    const auto head = std::min(n, mbuf_len(m));
    memcpy(dest, m->first.data() + 1, head);
    if (head < n) memcpy(static_cast<uint8_t *>(dest) + head, m->rest.data(), n - head);
    m->bytes += n;
    return 0;
}

bool txLocked, netLocked;
bool *gTxLock = &txLocked, *gNetLock = &netLocked;
void IOLockLock(bool *lock) {
    assert(!*lock && (lock == gTxLock || txLocked));
    *lock = true;
}
void IOLockUnlock(bool *lock) {
    assert(*lock && (lock == gNetLock || !netLocked));
    *lock = false;
}

unsigned wakes, gNetSendSize, gNetSendOk, gNetSendDown, gNetSendFull, gTxStalls;
void wakeTx() { assert(txLocked && !netLocked); ++wakes; }
WifiUserControl gUserControl;
bool gNetAttached = true;
sm8750_wifi_net_client gNetClient{};
struct {
    bool enterprise = true, txData = true, txEapol = true;
    uint8_t own[6] = {2, 1, 2, 3, 4, 5}, bssid[6] = {2, 1, 2, 3, 4, 6};
} gNetLink;
NetFrame ring[3];
NetQueue gTxQueue{ring, 3};
#include "send.inc"

struct Counts { unsigned calls = 0, bytes = 0; };
using Send = decltype(&sm8750_wifi_net_send_mbuf);
constexpr unsigned flags = SM8750_WIFI_CSUM_TCP4 | 0x80000000u;
unsigned pairs;

// Each call begins with an empty ring for both variants. Destroy the
// caller's mbuf before inspecting the queue to catch stale header retention.
void compare(const Bytes &frame, unsigned split, int expected, NetTraffic traffic = NetTraffic::data,
             bool view = true, unsigned declared = 0) {
    if (!declared) declared = unsigned(frame.size());
    const unsigned header = std::min(declared, kNativeEapolHeaderBytes);
    const bool valid = declared >= 14 && declared <= SM8750_WIFI_NET_FRAME_MAX;
    const bool direct = valid && view && split >= header;
    auto run = [&](Send send) {
        const unsigned start = gTxQueue.head, before = netQueueCount(gTxQueue);
        assert(before == 0);
        const unsigned wakesBefore = wakes, stalls = gTxStalls;
        Counts stats;
        {
            __mbuf packet(frame, split, view);
            assert(send(gNetClient.ctx, &packet, declared, 1, flags) == expected);
            stats = {packet.calls, packet.bytes};
        }
        assert(!txLocked && !netLocked);
        assert(wakes == wakesBefore + (expected == 0));
        assert(gTxStalls == stalls + (expected == EAGAIN));
        if (!expected) {
            const auto &f = ring[start];
            assert(f.length == declared && f.traffic == traffic);
            assert(f.csumFlags == (f.isControl() ? 0 : SM8750_WIFI_CSUM_TCP4));
            assert(memcmp(f.bytes, frame.data(), declared) == 0);
            netQueuePop(gTxQueue, true);
        } else {
            assert(gTxQueue.head == start);
        }
        assert(netQueueCount(gTxQueue) == before);
        return stats;
    };
    const auto a = run(sm8750_wifi_net_send_mbuf), b = run(send_view);
    const bool copiedHeader = valid && frame.size() >= header;
    const bool attemptedPayload = expected == 0 || (expected == EMSGSIZE && copiedHeader);
    assert(a.calls == unsigned(valid) + attemptedPayload);
    assert(a.bytes == (copiedHeader ? header : 0) + (expected == 0 ? declared : 0));
    assert(a.calls == b.calls + direct && a.bytes == b.bytes + (direct ? header : 0));
    if (split == 1500 && declared == 1500 && view && !expected)
        printf("TX 1500 B contiguous, calls %u -> %u, copied bytes %u -> %u\n",
               a.calls, b.calls, a.bytes, b.bytes);
    ++pairs;
}

int main() {
    gNetClient.ctx = &gNetClient;
    for (unsigned len : {13u, 14u, 18u, 21u, 22u, 23u, 64u, 1500u,
                         SM8750_WIFI_NET_FRAME_MAX, SM8750_WIFI_NET_FRAME_MAX + 1}) {
        Bytes frame(len);
        for (unsigned i = 0; i < len; ++i) frame[i] = uint8_t(17 * i + 3);
        const int status = len < 14 || len > SM8750_WIFI_NET_FRAME_MAX ? EMSGSIZE : 0;
        for (unsigned split = 0; split <= len; ++split) compare(frame, split, status);
        compare(frame, len, status, NetTraffic::data, false);
    }

    Bytes data(64, 42), eap(22);
    const uint8_t pdu[] = {2, 0, 0, 4, 2, 1, 0, 4};
    assert(netEapolFrame(eap.data(), eap.size(), gNetLink.own, gNetLink.bssid, pdu, sizeof pdu) == 22);
    for (unsigned split = 0; split <= eap.size(); ++split) {
        compare(eap, split, 0, NetTraffic::nativeEap);
        for (unsigned field : {0u, 6u, 15u, 17u, 21u}) {
            auto bad = eap;
            bad[field] ^= 3;  // Includes a forbidden EAPOL-Key and inconsistent lengths.
            compare(bad, split, ENETDOWN);
        }
    }
    gNetLink.enterprise = false;
    compare(eap, 22, ENETDOWN);
    gNetLink.enterprise = true;
    gNetLink.txData = false;
    compare(data, 64, ENETDOWN);
    gNetLink.txData = true;
    gNetAttached = false;
    compare(data, 4, ENETDOWN);
    gNetAttached = true;
    compare(Bytes(17), 17, EMSGSIZE, NetTraffic::data, true, 64);
    compare(Bytes(63), 30, EMSGSIZE, NetTraffic::data, true, 64);
    compare(Bytes(63), 12, EMSGSIZE, NetTraffic::data, true, 64);
    compare(data, 1, 0);

    // One data slot and one reserved control slot. Retry retains family ownership.
    for (Send send : {sm8750_wifi_net_send_mbuf, send_view}) {
        __mbuf packet(data, 64, true), auth(eap, 11, true);
        auto offer = [&](bool retry) { return send(gNetClient.ctx, &packet, 64, retry, flags); };
        assert(offer(true) == 0 && offer(false) == ENOBUFS && offer(true) == EAGAIN);
        assert(gTxQueue.stalled && netQueueCount(gTxQueue) == 1);
        assert(send(gNetClient.ctx, &auth, 22, 1, flags) == 0);
        netQueuePop(gTxQueue, true);
        assert(!netQueueResume(gTxQueue));
        netQueuePop(gTxQueue, true);
        assert(netQueueResume(gTxQueue) && offer(true) == 0);
        assert(memcmp(netQueuePeek(gTxQueue)->bytes, data.data(), data.size()) == 0);
        netQueuePop(gTxQueue, true);
        assert(send(nullptr, &packet, 64, 1, flags) == EINVAL);
        assert(send(gNetClient.ctx, nullptr, 64, 1, flags) == EINVAL);
    }
    assert(gNetSendDown && gNetSendFull && gNetSendSize && wakes == gNetSendOk);
    printf("PASS %u TX pairs, segmentation, filtering, ownership, stalls and retry\n", pairs);
}
