// SPDX-License-Identifier: BSD-2-Clause-Patent
// Two concurrent makers for the same variant must both observe the first publish.
#include "PipelineVariants.h"
#include <atomic>
#include <cassert>
#include <cstdio>
#include <thread>

int main() {
    PipelineVariants<int *> cache;
    int a = 1, b = 2;
    for (unsigned i = 0; i < 64; i++) {
        std::atomic<bool> entered{}, ready{};
        const uint64_t key = (uint64_t(1) << 32) | (uint64_t(i + 1) << 16) | 4;
        auto late = std::thread([&] {
            auto value = cache.find(key, [&]() -> std::optional<int *> {
                entered.store(true);
                entered.notify_one();
                ready.wait(false);
                return &b;
            });
            assert(value && *value == &a);
        });
        entered.wait(false);
        assert(cache.find(key, [&] { return &a; }) == &a);
        ready.store(true);
        ready.notify_one();
        late.join();
        assert(cache.find(key, []() -> std::optional<int *> { std::abort(); }) == &a);
    }
    puts("PASS 64 concurrent threadgroup variant publications");
}
