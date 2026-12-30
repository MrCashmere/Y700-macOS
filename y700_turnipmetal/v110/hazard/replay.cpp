// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Run the unmodified production HazardTable on independently owned C++ tables.
// No ARC, GPU execution or Apple runtime is simulated by a raw pointer.
#include "Hazards.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <memory>
#include <thread>
#include <vector>

struct Memory {
    std::atomic<uint64_t> _place{0};
    bool _tracked = true;
};
struct State {
    uint64_t writes = 0;
    size_t identity = 0;
};
constexpr size_t count = 2048, rounds = 32, workers = 4;

int main() {
    std::array<Memory,count> memory;
    std::array<std::thread,workers> threads;
    std::array<uint64_t,workers> assertions{};
    for (size_t id=0;id<workers;++id) {
        threads[id] = std::thread([&,id]{
            HazardTable<Memory,State> table,overlap;
            std::array<uint64_t,count> totals{};
            auto require=[&](bool value){assert(value);++assertions[id];};
            // All workers have independent tables, sharing the same memory's
            // atomic last-place cache. Vary insertion order to force rehashing
            // and cache collision across differently ordered tables.
            for (size_t r=0;r<rounds;++r) {
                for (size_t i=0;i<count;++i) {
                    size_t n=(i*109u+37u*id+19u*r)%count;
                    auto *m=&memory[n];
                    auto &s=table[m];
                    if (!totals[n]) s.identity=n+1;
                    require(s.identity==n+1);
                    require(s.writes==totals[n]);
                    ++s.writes;++totals[n];
                    // A hit always equals the original entry prior to table
                    // growth; other tables may temporarily steal the cache.
                    require(&table[m]==&s);
                    auto &o=overlap[m];
                    if (!o.writes) o.identity=(count+1)-n;
                    require(o.identity==(count+1)-n);
                    ++o.writes;
                    require(table[m].writes==totals[n]);
                    require(table.contains(m));
                    require(overlap.contains(m));
                }
            }
            require(table.entries().size()==count);
            require(overlap.entries().size()==count);
            for (auto const &entry:table.entries()) {
                size_t n=size_t(entry.memory-memory.data());
                require(n<count);
                require(entry.state.identity==n+1);
                require(entry.state.writes==rounds);
            }
            // Reuse/clear a table whose serial is still cached by memories.
            table.clear();
            require(table.entries().empty());
            for (size_t n=0;n<count;++n) {
                auto *m=&memory[n];
                require(!table.contains(m));
                require(overlap[m].writes==rounds);
                auto &s=table[m];
                require(s.writes==0 && s.identity==0);
            }
        });
    }
    for(auto &thread:threads) thread.join();
    uint64_t total=0;
    for(auto n:assertions) total+=n;
    printf("shared-memory independent-table actual header: %zu resources, %zu rounds, %zu workers, %llu assertions\n",
           count,rounds,workers,(unsigned long long)total);
}
