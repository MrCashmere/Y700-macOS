// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
// Called on the gadget thread, before either ownership flag is released.
// A Mac can still have ACM/NCM OUT transfers queued after the data mux moved.
// Use the same PHY wake, ENDTRANSFER, event drain and bounded halt sequence
// as device suspend. This does not gate clocks or initiate a controller reset.
template<class Gadget> inline bool y700Quiesce(Gadget &device) {
    return device.sleepDisconnect();
}
