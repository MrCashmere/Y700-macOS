/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* The USB-C port events' fan-out (PortEvents.h). A slot is claimed with a compare-and-swap on the claimed word, filled, and only then
 * published in the ready word (release); delivery reads the ready word (acquire) and calls each ready slot's client. Slots are never
 * freed: a client registers for the rest of the boot (kexts do not unload natively). */
/* Derived from y700-macos/drivers/soc/power/Sm8750Power/PortEvents.c. */
#include "PortEvents.h"

/* One writer: ErhaiPower's worker runs dispatch and session reset. Use
 * atomic payload accesses so even a reader interrupted during publication
 * does not race with the writer. A reset must not recycle sequence numbers:
 * clients live across charger restarts. */
static Sm8750PortEvent last;
static uint32_t version;

static void publish_snapshot(const Sm8750PortEvent *event)
{
    __atomic_add_fetch(&version, 1u, __ATOMIC_SEQ_CST);
    if (event) {
        __atomic_store_n(&last.sequence, event->sequence, __ATOMIC_SEQ_CST);
        for (unsigned i = 0; i < SM8750_PORT_EVENT_MAX; ++i)
            __atomic_store_n(&last.data[i], event->data[i], __ATOMIC_SEQ_CST);
    }
    __atomic_store_n(&last.length, event ? event->length : 0u, __ATOMIC_SEQ_CST);
    __atomic_add_fetch(&version, 1u, __ATOMIC_SEQ_CST);
}

void y700_pan_reset(void)
{
    publish_snapshot(0);
}

int y700_dp_snapshot(Sm8750PortEvent *out)
{
    if (!out) return 0;
    for (unsigned attempt = 0; attempt < 8; ++attempt) {
        const uint32_t v = __atomic_load_n(&version, __ATOMIC_SEQ_CST);
        if (v & 1u) continue;
        Sm8750PortEvent copy;
        copy.length = __atomic_load_n(&last.length, __ATOMIC_SEQ_CST);
        copy.sequence = __atomic_load_n(&last.sequence, __ATOMIC_SEQ_CST);
        for (unsigned i = 0; i < SM8750_PORT_EVENT_MAX; ++i)
            copy.data[i] = __atomic_load_n(&last.data[i], __ATOMIC_SEQ_CST);
        if (v != __atomic_load_n(&version, __ATOMIC_SEQ_CST)) continue;
        if (copy.length != SM8750_PORT_EVENT_MAX) break;
        *out = copy;
        return 1;
    }
    *out = (Sm8750PortEvent){0};
    return 0;
}

typedef struct {
    Sm8750PortClient client;
    void *context;
} PortSlot;

static PortSlot gSlots[SM8750_PORT_CLIENTS];
static uint32_t gClaimed, gReady, gSeen;

int sm8750_port_events(const Sm8750PortClient *client, void *context)
{
    if (!client || !client->event) return -2;
    for (unsigned i = 0; i < SM8750_PORT_CLIENTS; i++) {
        const uint32_t bit = 1u << i;
        uint32_t claimed = __atomic_load_n(&gClaimed, __ATOMIC_ACQUIRE);
        while (!(claimed & bit)) {
            if (__atomic_compare_exchange_n(&gClaimed, &claimed, claimed | bit, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
                gSlots[i].client = *client;
                gSlots[i].context = context;
                __atomic_fetch_or(&gReady, bit, __ATOMIC_SEQ_CST);
                return (int)i;
            }
        }
    }
    return -1;
}

uint32_t sm8750_port_seen(void)
{
    return __atomic_load_n(&gSeen, __ATOMIC_ACQUIRE);
}

unsigned sm8750_port_publish(const uint8_t *data, uint32_t length)
{
    const uint32_t sequence = __atomic_add_fetch(&gSeen, 1u, __ATOMIC_ACQ_REL);
    if (!data) return 0;
    Sm8750PortEvent event;
    event.sequence = sequence;
    event.length = length;
    const uint32_t keep = length < SM8750_PORT_EVENT_MAX ? length : SM8750_PORT_EVENT_MAX;
    for (uint32_t i = 0; i < SM8750_PORT_EVENT_MAX; i++) event.data[i] = i < keep ? data[i] : 0;
    /* Snapshot BEFORE sampling gReady. A racing registration sees this
     * publication via its snapshot, its callback or both. The DP client
     * deduplicates by sequence. Keep USB mode and HPD-low events too. */
    if (length >= 16 && !data[12] && data[0] == 0x0c && data[1] == 0x80 &&
        !data[2] && !data[3] && data[4] == 2 && !data[5] && !data[6] && !data[7] && data[8] == 0x16)
        publish_snapshot(length == SM8750_PORT_EVENT_MAX ? &event : 0);
    const uint32_t ready = __atomic_load_n(&gReady, __ATOMIC_SEQ_CST);
    unsigned called = 0;
    for (unsigned i = 0; i < SM8750_PORT_CLIENTS; i++) {
        if (!(ready & (1u << i))) continue;
        gSlots[i].client.event(gSlots[i].context, &event);
        called++;
    }
    return called;
}

#ifdef SM8750_PORT_EVENTS_TEST
void sm8750_port_reset_for_test(void)
{
    y700_pan_reset();
    for (unsigned i = 0; i < SM8750_PORT_CLIENTS; i++) {
        gSlots[i].client.event = 0;
        gSlots[i].context = 0;
    }
    __atomic_store_n(&gReady, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&gClaimed, 0u, __ATOMIC_RELEASE);
    __atomic_store_n(&gSeen, 0u, __ATOMIC_RELEASE);
}
#endif
