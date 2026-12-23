// SPDX-License-Identifier: BSD-2-Clause-Patent
// Interface to the pinned v0.14.0 kernel object, checked by build_power.py.
#include "power.h"
#include <stddef.h>
using namespace sm8750policy;
static_assert(offsetof(Inputs,screen) == 3 && offsetof(Inputs,sleepOn) == 7);
extern "C" void perform(void *, const Actions &, const Inputs &, bool)
    __asm__("__ZN12Sm8750Policy7performERKN12sm8750policy7ActionsERKNS0_6InputsEb");
extern "C" uint32_t y700_power_result(void *self, const Actions &a, uint32_t result) {
    // gather(false) wrote Inputs to fp-0x54, Actions starts at sp+0x20.
    // The old perform() did not use its Inputs argument, so x2 was dead.
    const auto &in = *reinterpret_cast<const Inputs *>(reinterpret_cast<uintptr_t>(&a)+0xcc);
    perform(self, a, in, false);
    const auto *p = static_cast<const uint8_t *>(self);
    // Same act and powerKey fields tested by callPlatformFunction.
    return y700power::decision(result, in, p[0xa0] == 1 && p[0xac] == 1);
}
