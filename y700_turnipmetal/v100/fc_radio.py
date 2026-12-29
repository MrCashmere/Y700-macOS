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
    data = sp.check_output(['git', '-C', root, 'archive', FC_HEAD, '--', BOARD, 'y700-macos/drivers/common/geni',
        'y700-macos/drivers/common/rpmh', 'y700-macos/drivers/common/fat',
        'y700-macos/drivers/common/include', 'y700-macos/boards/erhai/board.toml',
        'y700-macos/drivers/soc/wifi/board-header.py', 'y700-macos/tests/host-tests.toml'])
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
    # Keep the original FC reply/session state (including abandoned tty
    # command credit). Adapt only the two reviewed on-wire field semantics.
    helper=Path(__file__).with_name('LeScanPolicy.h')
    shutil.copyfile(helper,bt/helper.name)
    shim=bt/'ErhaiBtHciShim.h';text=shim.read_text()
    text=edit(text,'#include <stdint.h>','#include <stdint.h>\n#include "LeScanPolicy.h"')
    text=edit(text,'      if ((params[0] & 0x01u) != 0u) {','      params[0] = y700::bt::retainConnectionUpdate(params[0]);\n      if ((params[0] & 0x01u) != 0u) {')
    text=edit(text,'[9]=core0_en, [13]=dup_filter,','[3]=common dup_filter, [9]=core0_en, [13]=priority,')
    text=edit(text,'startSrsScanTranslation(0x39u, 1u, params[13],','startSrsScanTranslation(0x39u, 1u, y700::bt::multiCoreDuplicate(params, plen),')
    shim.write_text(text)
    # Update only the two obsolete donor wire oracles; keep original fixtures
    # and assert e.g. 0x1002 is not changed and MC priority differs from filter.
    p=bt/'tests/bt_host.cpp';text=p.read_text()
    text=edit(text,'0x61a7b (bits already there)','0x61a7b (missing link-update bit)')
    text=edit(text,'0x61a7b/0x1002 untouched','0x61a7b -> 0x61a7f, 0x1002 untouched')
    text=edit(text,'shim.leMaskPatched == 2 && froms[0]','shim.leMaskPatched == 3 && froms[0]')
    text=edit(text,'tos[1] == 0x061a7b','froms[1] == 0x061a7b && tos[1] == 0x061a7f')
    p.write_text(text)
    p=bt/'tests/hci_shim.cpp';text=p.read_text()
    text=edit(text,'  mcStart[4 + 13] = 0x02u;  // filter_dup = 2 (reset per period)',
                   '  mcStart[4 + 3] = 0x02u;   // duplicate filter 2\n  mcStart[4 + 13] = 0x01u;  // priority deliberately different')
    tests=Path(__file__).with_name('le-scan.inc').read_text()
    text=edit(text,'}  // namespace\n\nint main()\n{',tests+'\n}  // namespace\n\nint main()\n{\n  testFcScanPolicy();')
    p.write_text(text)
    sp.run(['git', 'apply', '--no-index', '--whitespace=error', Path(__file__).with_name('bt-park.patch')],
           cwd=out/'y700-macos', check=True)
    return bt


def prepare_test(bt, target, regression):
    # Add our focused actual-port model; every original FC test still runs.
    src = (bt / 'tests/sleep_resume_host.cpp').read_text()
    src = edit(src, '#include "BtBringup.h"', '#include "BtBringup.h"\n#include "H4TxPolicy.h"')
    src = edit(src, 'int main()\n{', regression.read_text() +
               '\nint main()\n{\n  testFcRuntimeFrameAtomicity();')
    target.write_text(src)
