// SPDX-License-Identifier: BSD-2-Clause-Patent
// Based on the policy and panel-follow approach in chenyuhao0628/legion-y700-gen4-macos
// 0c58a09, patches 05/06, pitfall #50. Keep the board's existing USB loan on display sleep.
#pragma once
#include <stddef.h>
#include "Policy.h"

namespace y700dp {
// This hook runs only on the power-key pathway. Never swallow a batch,
// a lid action, a wake, or the ordinary HID fallback.
template<class Docked>
bool displayOnly(const sm8750policy::Actions &a, uint32_t result, Docked docked) {
    using namespace sm8750policy;
    // The pinned power-key stub stores the first action at sp+0x20 and
    // the count at sp+0xe0. See the call-site audit in y700_power/build_power.py.
    static_assert(offsetof(Actions, n) == 0xc0 && offsetof(Action, value) == 4);
    return result == 0 && a.n == 1 && a.a[0].kind == Kind::root &&
           a.a[0].value == kSleepNow && docked();
}
}
