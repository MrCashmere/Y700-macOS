// SPDX-License-Identifier: GPL-2.0-only
#include "Output.h"

namespace y700dpa {
// Compile against the future owner's interface. No physical addresses are
// mapped by this directory and there are no constructors registering services.
struct Backend {
    bool current(uint64_t,uint64_t);
    bool linkClocked(uint64_t);
    uint32_t rd(uint64_t);
    void wr(uint64_t,uint32_t);
    bool clean(const void *,unsigned);
    bool dspGone(uint64_t);
};
template class Output<Backend>;
}
