// SPDX-License-Identifier: GPL-2.0-only
#include "Sm8750DpBridge.h"
#include "Dock.h"
namespace y700dock {
// Only the board's existing hardware owners may supply these observations.
struct Backend {
    bool comboHeld(uint64_t);
    bool comboCurrent(uint64_t);
    bool dataCurrent(uint64_t,uint64_t);
    bool dataHeld(uint64_t,uint64_t);
    bool displayAccessible(uint64_t);
    bool framebufferReady(uint64_t);
    bool linkClocked(uint64_t);
    bool dspCurrent(uint64_t);
    bool dspGone(uint64_t);
    bool clean(const void *,unsigned);
    uint32_t rd(uint64_t);
    void wr(uint64_t,uint32_t);
    bool glueClocked();
    void delayUs(unsigned);
    void sleepMs(unsigned);
};
template class Dock<Backend,sm8750dpbridge::DpBridge>;
}
