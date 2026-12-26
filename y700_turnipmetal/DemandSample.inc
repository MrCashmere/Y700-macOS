// SPDX-License-Identifier: BSD-2-Clause-Patent
// Only the domain lock holder can sample and reserve a speculative drop.
// A publisher either invalidates that sample or observes the completed OPP
// before deciding whether its own event requires a write.
struct DemandSample {
    static constexpr uint32_t changed = 1, writing = 2;
    uint32_t *flags = nullptr;
    bool reserved = false;

    static void publish(unsigned d) {
        if (__atomic_fetch_or(&schedState.demandFlags[d], changed, __ATOMIC_ACQ_REL) & writing) {
            FcGuard wait(schedState.fcLock[d]);
        }
    }
    void begin(unsigned d) {
        flags = &schedState.demandFlags[d];
        __atomic_exchange_n(flags, 0u, __ATOMIC_ACQ_REL);
    }
    bool reserve() {
        uint32_t clean = 0;
        reserved = __atomic_compare_exchange_n(flags, &clean, writing, false, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED);
        return reserved;
    }
    ~DemandSample() {
        if (reserved) __atomic_fetch_and(flags, ~writing, __ATOMIC_RELEASE);
    }
};
