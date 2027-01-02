# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Replace G130's scheduler-dependent surface fixture with explicit rendezvous.
The hook compiles only with GPU_HOST_TEST and observes successful piece completion
after the actual GpuSpace lock has been released. It never changes page tables,
submissions, production locking, or native builds.
"""
from pathlib import Path
import hashlib
def sha(data): return hashlib.sha256(data).hexdigest()
def replace_once(text, old, new):
    if text.count(old)!=1: raise ValueError("G130 fixture anchor mismatch: "+old[:80])
    return text.replace(old,new)

PREIMAGES = {
    "kernel/GpuSpace.cpp":"ff1a5f0fcd5fac9ad18f2bb605905e5fd6975cde6d981c069f78bf8a8f4f3363",
    "tests/kernel/GpuHost.h":"b4eb34185475a38ab260e7ee9cd1d003a66fbf9b00f7ef520f26f37345cdf2bf",
    "tests/kernel/gpu-device.cpp":"95744880b1fe8728c5926e4d5da33fa74423a130b123775079e51fdb79a47371",
}

def apply(graphics: Path):
    sources = {}
    for name, digest in PREIMAGES.items():
        data = (graphics/name).read_bytes()
        if sha(data) != digest: raise ValueError("G130 host fixture preimage mismatch: " + name)
        sources[name] = data.decode()
    name="tests/kernel/GpuHost.h"
    sources[name]=replace_once(sources[name],"#include <algorithm>",'''#include <algorithm>
#include <atomic>
// Host-only piece observation; nullptr outside the explicit rendezvous fixture.
inline std::atomic<void (*)(uint64_t,bool)> FcHostSpacePieceHook{nullptr};''')
    name="kernel/GpuSpace.cpp"
    s=sources[name]
    s=replace_once(s,"namespace {\nenum",'''namespace {
#ifdef GPU_HOST_TEST
// Declare before the lock guard: on a successful piece the hook observes the
// state AFTER the real guard has unlocked, including a continue/break.
struct FcHostPieceWitness {
    uint64_t at;
    bool mapping;
    bool complete=false;
    ~FcHostPieceWitness() {
        if (complete) if (auto observe=FcHostSpacePieceHook.load(std::memory_order_acquire)) observe(at,mapping);
    }
};
#endif
enum''')
    s=replace_once(s,'''            GpuHeld held(lock_);
            if(!attached_ || dead_)return kIOReturnNotReady;
            need=free_pages_;''','''#ifdef GPU_HOST_TEST
            FcHostPieceWitness witness{at,true};
#endif
            GpuHeld held(lock_);
            if(!attached_ || dead_)return kIOReturnNotReady;
            need=free_pages_;''')
    s=replace_once(s,'''            if(!status) {*done+=piece;continue;}''','''            if(!status) {
#ifdef GPU_HOST_TEST
                witness.complete=true;
#endif
                *done+=piece;continue;
            }''')
    s=replace_once(s,'''            const uint64_t piece=pieceOf(iova,end);
            GpuHeld held(lock_);''','''            const uint64_t piece=pieceOf(iova,end);
#ifdef GPU_HOST_TEST
            FcHostPieceWitness witness{iova,false};
#endif
            GpuHeld held(lock_);''')
    s=replace_once(s,'''            iova+=piece;
        }
    }
    /* After the last''','''#ifdef GPU_HOST_TEST
            witness.complete=true;
#endif
            iova+=piece;
        }
    }
    /* After the last''')
    sources[name]=s
    name="tests/kernel/gpu-device.cpp"
    s=replace_once(sources[name],"#include <list>","#include <list>\n#include <semaphore>")
    old=s[s.index("    /* The other program submits once the first page has changed:"):s.index("\n}\n\n/* To wire a large surface")]
    new='''    // Rendezvous after the first piece has unlocked, before remaining
    // pieces. No dependence on the host scheduler finding a short interval.
    // A regression holding the space lock still fails (bounded wait).
    const auto beside=[&](auto change,bool mapping) {
        const bool before=valid(first);
        CHECK(before!=mapping);
        struct Rendezvous {
            uint64_t target;
            bool mapping;
            std::binary_semaphore ready{0}, done{0};
            std::atomic<bool> seen{false};
        } rendezvous{s.iova,mapping};
        static std::atomic<Rendezvous *> active{nullptr};
        active.store(&rendezvous,std::memory_order_release);
        FcHostSpacePieceHook.store(+[](uint64_t at,bool mapped) {
            auto *r=active.load(std::memory_order_acquire);
            if (!r || r->target!=at || r->mapping!=mapped || r->seen.exchange(true)) return;
            r->ready.release();
            CHECK(r->done.try_acquire_for(std::chrono::seconds(10)));
        },std::memory_order_release);
        std::thread program([&] {
            CHECK(rendezvous.ready.try_acquire_for(std::chrono::seconds(10)));
            CHECK(valid(first)!=before);
            b.submit(theirs.handle,{{ib}});
            CHECK(valid(last)==before);
            rendezvous.done.release();
        });
        change();
        program.join();
        FcHostSpacePieceHook.store(nullptr,std::memory_order_release);
        active.store(nullptr,std::memory_order_release);
        CHECK(rendezvous.seen);
        CHECK(valid(last)!=before);
        rig.run();
    };
    beside([&] {rig.squeeze();},false);
    beside([&] {use();rig.settle();},true);'''
    sources[name]=replace_once(s,old,new)
    for name, text in sources.items():
        (graphics/name).write_text(text)
    return {name:sha((graphics/name).read_bytes()) for name in sources}
