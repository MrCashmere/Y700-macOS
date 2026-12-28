// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "Aw86937.h"
// Emit the complete paired FC chip implementation. External functions are
// deliberately unresolved; do not link a transport, waveform or device.
struct FCPort {
    bool read(unsigned,uint8_t,uint8_t *,unsigned);
    bool write(unsigned,uint8_t,const uint8_t *,unsigned);
    bool allowed() const;
    void reset(unsigned);
    void sleep(unsigned);
};
template struct y700aw::Pair<FCPort>;
