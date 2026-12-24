# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Host-only view of exactly the bridge compiled for arm64e in this test."""
from pathlib import Path
import sys

out = Path(sys.argv[1])
dp = out / 'drivers/soc/dp'
h = (dp/'Sm8750DpBridge.h').read_text()
cpp = (dp/'Sm8750DpBridge.cpp').read_text()
# Omit IOKit declarations. Expose simulated windows to the test fixture.
head = h[h.index('class DpBridge {'):].replace('private:', 'public:')
head = head.replace(' __printflike(2, 3)', '')
(out / 'Model.h').write_text('class IOService; class IOMemoryMap;\nnamespace sm8750dpbridge {\n' + head)


def section(start, end):
    a = cpp.index(start)
    return cpp[a:cpp.index(end, a)]


def method(start):
    return section(start, '\n}') + '\n}\n'


# Keep all PHY/clock configuration, MSA/TU, stream and unwind code. Replace
# mapping, AUX transport, IRQs, logging and the DPU with the local test sink.
body = ''.join([
    'namespace sm8750dpbridge {\n',
    section('constexpr uint32_t kCbcEnable', 'inline uint32_t encodeDpAuxTrans'),
    method('DpBridge::DpBridge()'),
    method('uint32_t DpBridge::rd('), method('void DpBridge::wr('),
    method('bool DpBridge::waitBits('), method('bool DpBridge::branchOn('),
    section('void DpBridge::setEnableMode(', 'void DpBridge::setOwner('),
    cpp[cpp.index('bool DpBridge::qmpPowerUp()'):],
])
(out / 'Model.inc').write_text(body)
