// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
inline Route route(unsigned cc, uint64_t expires=100) {
    Route r{};
    Sm8750UsbcObservation o{};
    o.version=o.owned=o.ready=o.valid=o.generation=o.seq=o.connector=1;
    o.updated_ms=10; o.expires_ms=expires; o.status_bytes=9; o.ucsi_version=0x120;
    o.status[2]=0x3b; o.status[3]=0x40;
    assert(r.status(o,12,1));
    sm8750ucsi::PortNotification n{};
    n.ok=n.full=true; n.mux=sm8750ucsi::kMuxUsb3; n.orientation=cc-1;
    assert(r.event(n,1,0,13));
    return r;
}
