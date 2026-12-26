// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <atomic>
#include <cassert>
#include <cstdio>
#include <thread>
#include "Servreg.h"
#define IOLog(...) ((void)how)
static void beforePublish(), afterPublish(), afterRead();
static bool locked;
static unsigned callbacks, level, generation;
static void IOLockUnlock(int lock) { assert(locked && lock==4); locked=false; }
static void erhai_adsp_charger_domain(unsigned state,unsigned ups) {
    assert(!locked);
    ++callbacks; level=state; generation=ups;
}
#include "domain.inc"

constexpr uint32_t up=SERVREG_STATE_UP, down=0x0fffffffu;
static bool interleave, restart;
static void expect(unsigned state,unsigned ups) {
    uint32_t count;
    assert(sm8750_qrtr_charger_pd(&count)==state && count==ups);
    assert(sm8750_qrtr_charger_pd(nullptr)==state);
}
static void beforePublish() { if (interleave) expect(down,1); }
static void afterPublish() { if (interleave) expect(up,2); }
static void afterRead() {
    if (restart) {
        restart=false;
        pdState(up,"reader paused");
    }
}
static void flush() {
    locked=true;
    deliver(4);
    assert(!locked);
}

int main() {
    expect(0,0);
    pdState(up,"register"); flush();
    assert(callbacks==1 && level==up && generation==1);
    pdState(up,"duplicate"); flush(); assert(callbacks==1);
    pdState(down,"down"); flush(); assert(callbacks==2 && level==down && generation==1);
    interleave=true;
    pdState(up,"new generation");
    interleave=false; flush(); assert(callbacks==3 && level==up && generation==2);
    pdState(down,"notifier");
    restart=true;
    uint32_t count;
    assert(sm8750_qrtr_charger_pd(&count)==down && count==2);
    expect(up,3); flush(); assert(callbacks==4 && level==up && generation==3);
    pdState(0,"link down"); expect(0,3);
    pdState(down,"down while offline"); expect(down,3);
    pdState(down,"duplicate down"); expect(down,3);
    pdState(0x2fffffffu,"early down"); expect(0x2fffffffu,3);
    pdState(0,"notifier gone"); expect(0,3);
    __atomic_store_n(&gChargerSnapshot,uint64_t(UINT32_MAX)<<32,__ATOMIC_RELEASE);
    pdState(up,"wrap"); expect(up,0);
    pdState(0,"clear"); expect(0,0);

    // A single router thread publishes, independent clients sample.
    constexpr unsigned cycles=50000;
    std::atomic<bool> ready=false,done=false;
    std::thread reader([&] {
        unsigned last=0;
        ready=true;
        do {
            uint32_t n;
            const auto s=sm8750_qrtr_charger_pd(&n);
            assert(n>=last && n<=cycles && (s==up ? n!=0 : s==n));
            last=n;
        } while (!done);
    });
    while (!ready) std::this_thread::yield();
    for (unsigned i=1;i<=cycles;++i) {
        pdState(up,"up"); pdState(i,"other");
    }
    done=true; reader.join();
    expect(cycles,cycles);
    puts("PASS QRTR generation pair, interleaved restart, callback, wrap and 50000 reconnects");
}
