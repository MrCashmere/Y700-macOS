# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""FC H4 normal runtime/park adaptation; bootstrap cancellation stays immediate."""
import io
import shutil
import tarfile
import subprocess as sp
from pathlib import Path

FC_HEAD = '7fd1e81b41c9795f7cb82776fdac843db0c66813'
BOARD = 'y700-macos/drivers/soc/bluetooth'


def edit(s, old, new):
    if s.count(old) != 1:
        raise ValueError('FC Bluetooth adaptation: unexpected pinned source')
    return s.replace(old, new)


def stage(root, out):
    # Preserve the FC shim, board-specific route, complete TTY implementation,
    # exact original BSD notices/credits and the local fixed-session semantics.
    data = sp.check_output(['git', '-C', root, 'archive', FC_HEAD, '--', BOARD, 'y700-macos/drivers/common/geni'])
    out.mkdir()
    with tarfile.open(fileobj=io.BytesIO(data)) as a:
        a.extractall(out, filter='data')
    bt = out / BOARD
    bring = bt / 'BtBringup.h'
    text = bring.read_text()
    old = 'inline int portSend(Port &p, const uint8_t *b, size_t n, unsigned timeoutMs)'
    text = edit(text, old, '''// FC candidate: the normal H4 endpoint parks and retains the controller.
 // A firmware/setup abort instead powers down it; preserve immediate cancellation there.
enum class TxCancellation { EveryPoll, BeforeStartOnly };
inline int portSend(Port &p, const uint8_t *b, size_t n, unsigned timeoutMs,
                    TxCancellation cancellation = TxCancellation::EveryPoll)'''.replace('\n //','\n//'))
    start = text.index('inline int portSend(')
    end = text.index('\n}', start) + 2
    method = text[start:end]
    if method.count('    if (cancelled(hw)) {') != 2:
        raise ValueError('unexpected FC TX cancellation sites')
    method = method.replace('    if (cancelled(hw)) {',
                            '    if (cancellation == TxCancellation::EveryPoll && cancelled(hw)) {')
    text = text[:start] + method + text[end:]
    bring.write_text(text)
    driver = bt / 'Sm8750Bluetooth.cpp'
    shutil.copyfile(Path(__file__).with_name('H4TxPolicy.h'), bt / 'H4TxPolicy.h')
    text = edit(driver.read_text(), '#include "BtBringup.h"', '#include "BtBringup.h"\n#include "H4TxPolicy.h"')
    begin = text.index('      ++fTxPackets;\n      // Bounded')
    end = text.index('      (void)portPoll(p);', begin)
    text = text[:begin] + '''      // FC keeps the running controller through a UART park. Once an H4 frame starts
      // it must either finish inside its original deadline, or the endpoint goes down.
      const int rc = portSend(p, fShim->txBuf, n, 1000, TxCancellation::BeforeStartOnly);
      const auto result = y700::bt::finishFrame(*fShim, fTxPackets, rc);
      if (result == y700::bt::FrameResult::Park) break;
      if (result == y700::bt::FrameResult::RadioDown) {
        note("bt-path1: H4 TX failed (%d); endpoint unavailable", rc);
        tearDownRadio(EIO);
        return;
      }
''' + text[end:]
    driver.write_text(text)
    return bt


def prepare_test(bt, target, regression):
    # Add our focused actual-port model; every original FC test still runs.
    src = (bt / 'tests/sleep_resume_host.cpp').read_text()
    src = edit(src, '#include "BtBringup.h"', '#include "BtBringup.h"\n#include "H4TxPolicy.h"')
    src = edit(src, 'int main()\n{', regression.read_text() +
               '\nint main()\n{\n  testFcRuntimeFrameAtomicity();')
    target.write_text(src)
