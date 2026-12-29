// SPDX-License-Identifier: BSD-2-Clause-Patent
// Run the real pump and its surrounding worker iteration with SleepBoard and
// the in-memory tty. No kernel scheduling, registration or device operations.
// @BOARD@
#include "qbt_transport.h"
#include <sys/param.h>
#include <cerrno>

template<class... Args> void note(Args...) {}
struct selinfo {};
static int bt_tty_lock;
void lck_mtx_lock(int *) { CHECK(!bt_tty_lock++); }
void lck_mtx_unlock(int *) { CHECK(!--bt_tty_lock); }
void wakeup(void *) {}
void selwakeup(selinfo *) {}
void bt_tty_make_node() {}
#define BT_TTY_FIFO QBT_TTY_FIFO_BYTES
#define BT_LOG note
// @TTY@

static Hw gHw;
static volatile bool gAbort;
static unsigned phase;
static uint64_t nowUs() { return gHw.nowUs(gHw.ctx); }
static const uint8_t *gAddress = kAddr;
// @OPTIONS@
struct ErhaiBtUartIrq {
  bool canSleep = false;
  unsigned masks = 0;
  struct { unsigned load() { return 0; } } wake;
  void mask(bool clear) { CHECK(clear); ++masks; }
  void publish(void *) {}
  bool sleepIfIdle(bool idle, uint32_t, bool) {
    canSleep = idle;
    CHECK(!masks || !idle);
    phase = 1;
    return false;
  }
};
using IOLock = int;
using IOService = int;
using wait_result_t = int;
struct Sm8750Bluetooth {
  // @MEMBERS@
  template<class... Args> void setProperty(Args...) {}
  bool fast = false;
  void step() {
    phase = 0;
    // @ITERATION@
    fast = fastYield;
  }
};
// @DRIVER@

static void txFailure(bool preheld)
{
  SleepBoard b;
  if (preheld) b.gcc[kGccQup2Vote] = kVoteBits;
  gB = {};
  gHw = hwFor(b);
  CHECK(bringUp(gB, gHw, bringupOptions(4, true), fwFor(b), gNvm, sizeof gNvm) == kBtOk);
  CHECK(gB.up && gB.uart.added == (preheld ? 0u : kVoteBits));
  gB.port.raw = gStream;
  gB.port.rawCap = QBT_TTY_FIFO_BYTES;
  ErhaiBtHciShim shim{};
  Sm8750Bluetooth worker{};
  worker.fTransport = true;
  worker.fShim = &shim;
  worker.fBootError = 0;
  bt_tty = {};
  bt_tty.open = true;
  CHECK(qbt_transport_active());

  static unsigned afterOff[2], healthy[2];
  for (unsigned i : {0, 1}) afterOff[i] = healthy[i] = 0;
  gHw.read = [](void *ctx, unsigned win, uint32_t off) {
    auto &board = *static_cast<SleepBoard *>(ctx);
    if (win == kWinSe && off == kRxFifoStatus) {
      if (board.railsPuts) ++afterOff[phase];
      else ++healthy[phase];
    }
    return board.read(win, off);
  };
  worker.step();
  CHECK(healthy[0] >= 2 && healthy[1] == 1 && !b.unclocked && !worker.fBootError);

  // Block CTS after the first word of the scan translated from Broadcom opcode 0xfe29.
  const uint8_t scan[] = {1, 0x29, 0xfe, 9, 0x43, 2, 1, 0, 1, 0, 0, 0, 0};
  const std::vector<uint8_t> firstWord = {1, 0x42, 0x20, 6};
  std::vector<uint8_t> wire;
  b.wire = &wire;
  b.holdCts = true;
  bt_tty_fifo_put(bt_tty.tx, bt_tty.tx_head, &bt_tty.tx_len, scan, sizeof scan);
  bt_tty.tx_dirty = true;
  const auto bytes = gB.port.txBytes;
  worker.step();
  CHECK(wire == firstWord && gB.port.txTimeouts == 1 && gB.port.txBytes == bytes);
  CHECK(worker.fBootError == EIO && bt_tty.boot == EIO && !qbt_transport_active());
  CHECK(!gB.up && !gB.port.raw && !gB.uart.engineUp && !b.powered && b.railsPuts == 1);
  CHECK(gB.uart.clocked == preheld && b.clocked() == preheld && worker.fUartIrq.masks == 1);
  CHECK(phase == 1 && !worker.fSessionActive);
  CHECK(!afterOff[0]);
  CHECK(!afterOff[1]);
  CHECK(!b.unclocked);
  worker.step();
  CHECK(!phase && !gB.up && b.railsPuts == 1 && !afterOff[0] && !afterOff[1]);
  std::printf("TX fault: shared vote=%d, FIFO reads after power down=%u/%u\n", preheld, afterOff[0], afterOff[1]);
}

#ifdef Y700_STAGED_BT
// The actual worker must be allowed to wait while the shim owns the wire.
// An abandoned tty has no drain credit, but the next tty must still wait.
static void queuedBehindTranslation(bool scan, bool abandoned)
{
  SleepBoard b;
  gB = {};
  gHw = hwFor(b);
  CHECK(bringUp(gB, gHw, bringupOptions(4, true), fwFor(b), gNvm, sizeof gNvm) == kBtOk);
  gB.port.raw = gStream;
  gB.port.rawCap = QBT_TTY_FIFO_BYTES;
  ErhaiBtHciShim shim{};
  Sm8750Bluetooth worker{};
  worker.fTransport = true;
  worker.fShim = &shim;
  worker.fBootError = 0;
  bt_tty = {};
  bt_tty.open = true;
  worker.step();
  if (scan) {
    shim.scanTrans = ErhaiBtHciShim::ScanTrans::WaitParams;
    shim.scanReplyOpcode = 0xfdd0;
    if (abandoned) shim.resetSession();
  } else {
    shim.advRandTrans = ErhaiBtHciShim::AdvRandTrans::WaitParams;
  }
  const uint8_t readVersion[] = {1, 1, 0x10, 0};
  bt_tty_fifo_put(bt_tty.tx, bt_tty.tx_head, &bt_tty.tx_len, readVersion, sizeof readVersion);
  CHECK(shim.translating() && shim.txPending() == !abandoned);
  worker.step();
  CHECK(worker.fUartIrq.canSleep && !worker.fast && bt_tty.tx_len == sizeof readVersion);
  qbt_transport_drain_waiters = 1;
  worker.step();
  CHECK(!worker.fUartIrq.canSleep && !worker.fast && bt_tty.tx_len == sizeof readVersion);
  qbt_transport_drain_waiters = 0;
  shim.scanTrans = ErhaiBtHciShim::ScanTrans::Idle;
  shim.advRandTrans = ErhaiBtHciShim::AdvRandTrans::Idle;
  CHECK(shim.hasTxWork(true));
  const auto sent = gB.port.txBytes;
  worker.step();
  CHECK(!bt_tty.tx_len && gB.port.txBytes == sent + sizeof readVersion);
  safeOff(gB,gHw,bringupOptions(4,false));
}
#endif

int main()
{
#ifdef Y700_STAGED_BT
  queuedBehindTranslation(true,false);
  queuedBehindTranslation(true,true);
  queuedBehindTranslation(false,false);
  std::puts("FC translated HCI waiting, abandoned credit and queued TX progress checked");
#endif
  txFailure(false);
  txFailure(true);
  return failures ? 1 : 0;
}
