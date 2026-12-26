// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included in ErhaiPower after the worker-owned session.
extern "C" uint64_t y700_data_route(const Sm8750ChargeContract *, uint64_t);

static uint64_t usbReport() {
    uint32_t pd;
    const bool ready = session.ready && sm8750_qrtr_charger_pd(&pd)==pdUp && pd==session.pd;
    IOLockLock(runtime.lock);
    const bool current = ready && runtime.up && runtime.epoch==session.epoch;
    // Ignore unrelated battery/pen traffic arriving during pump().
    bool pending = false;
    for (unsigned i=0; i<runtime.count && !pending; ++i) {
        const auto owner=pbat_le32(runtime.inbox[(runtime.head+i)%slots].bytes);
        pending = owner==SM8750_CONTRACT_OWNER || owner==USBC_PAN_OWNER;
    }
    IOLockUnlock(runtime.lock);
    const uint64_t route = !current ? Y7UsbVersion :
        pending ? y7UsbRoute(0,Y7UsbChecking,0) : y700_data_route(&session.contract,uptimeMs());
    // A missing or stale role does not mean xHCI has been returned.
    const unsigned owners = y700_dock_users();
    return route | (owners & DockRole ? Y7UsbRole : 0) | (owners & DockLoan ? Y7UsbLoan : 0);
}

static void syncUsbRoute() {
    static uint64_t published;
    if (__atomic_load_n(&dockState,__ATOMIC_ACQUIRE)==dockRunning) {
        const uint64_t value=usbReport();
        const bool changed = value!=published;
        if (changed && runtime.service->setProperty(Y7_USB_ROUTE,value,64)) published=value;
        if (value==published && (!changed || usbReport()==value) &&
            __atomic_load_n(&dockState,__ATOMIC_ACQUIRE)==dockRunning) return;
    }
    // Stop can race registration or publication. Only the worker writes.
    if (published) runtime.service->removeProperty(Y7_USB_ROUTE);
    published=0;
}
