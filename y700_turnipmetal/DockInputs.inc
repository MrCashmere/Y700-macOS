// SPDX-License-Identifier: BSD-2-Clause-Patent
// In the experimental ErhaiPower ports unit, alongside UCSI/PAN admission.
#include "DockInputs.h"

static unsigned dockUsers, dockRetired;
static void (*dockNotify)();

extern "C" void y700_dock_activity(unsigned source, bool active, unsigned report) {
    if (source==DockDisplay && !active)
        __atomic_store_n(&dockRetired,report,__ATOMIC_RELEASE);
    const auto old = active ? __atomic_fetch_or(&dockUsers,source,__ATOMIC_ACQ_REL)
                            : __atomic_fetch_and(&dockUsers,~source,__ATOMIC_ACQ_REL);
    if (bool(old & source) == active) return;
    if (auto notify = __atomic_load_n(&dockNotify,__ATOMIC_ACQUIRE)) notify();
}

extern "C" unsigned y700_dock_users(unsigned *retired) {
    const auto mask=__atomic_load_n(&dockUsers,__ATOMIC_ACQUIRE);
    if (retired) *retired=__atomic_load_n(&dockRetired,__ATOMIC_ACQUIRE);
    return mask;
}

extern "C" void y700_dock_listen(void (*notify)()) {
    __atomic_store_n(&dockNotify,notify,__ATOMIC_RELEASE);
}
