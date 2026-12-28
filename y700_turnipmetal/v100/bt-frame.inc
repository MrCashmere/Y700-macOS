// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Compiled into FC's own sleep_resume_host fixture, not the device driver.
static void testFcRuntimeFrameAtomicity()
{
  // The same helper called by pump() must preserve the exact txReady frame
  // and completion count independently of whether a pending scan owns credit.
  ErhaiBtHciShim shim;
  shim.txReady = true; shim.txHave = shim.txNeed = 5;
  shim.txBuf[0] = 1; shim.txBuf[1] = 0x03; shim.txBuf[2] = 0x0c; shim.txBuf[3] = 1;
  shim.txBuf[4] = 0x77;
  uint64_t sent = 9;
  CHECK(y700::bt::finishFrame(shim, sent, kBtCancelled) == y700::bt::FrameResult::Park);
  CHECK(shim.txReady && shim.txHave == 5 && shim.txBuf[4] == 0x77 && sent == 9);
  CHECK(shim.pullFrame([](uint8_t *, uint32_t) -> uint32_t { return 0; }) == 1);
  CHECK(y700::bt::finishFrame(shim, sent, kBtTx) == y700::bt::FrameResult::RadioDown);
  CHECK(shim.txReady && sent == 9); // device's actual teardown clears it
  CHECK(y700::bt::finishFrame(shim, sent, kBtOk) == y700::bt::FrameResult::Complete);
  CHECK(!shim.txReady && !shim.txHave && sent == 10);
  for (bool timeout : {false, true}) {
    SleepBoard b;
    Hw hw = hwFor(b);
    gB = Bringup{};
    CHECK(bringUp(gB, hw, level4Options(), fwFor(b), gNvm, sizeof gNvm) == kBtOk);
    std::vector<uint8_t> wire;
    b.wire = &wire;
    const uint8_t frame[254] = {0x01, 0x00, 0xfc, 250};
    // Cancel only after the first UART word. Throttle the FIFO so that the
    // test sees a real pending cancellation at a blocked write/done poll.
    hw.write = [](void *ctx, unsigned win, uint32_t off, uint32_t value, const char *what) {
      auto &board = *static_cast<SleepBoard *>(ctx);
      board.write(win, off, value, what);
      if (win == kWinSe && off == kTxFifo && board.wire->size() == 4) {
        board.holdCts = true;
        board.blockedAtUs = board.us;
      }
    };
    hw.cancelled = [](void *ctx) { return static_cast<SleepBoard *>(ctx)->wire->size() >= 4; };
    if (!timeout) {
      // Keep CTS low for 50us after one word, then reopen it. The cancellation
      // flag stays true, i.e. recovery is not an accidental clear of abort.
      hw.udelay = [](void *ctx, unsigned us) {
        auto &board = *static_cast<SleepBoard *>(ctx);
        board.us += us;
        if (board.holdCts && board.us - board.blockedAtUs >= 50) board.holdCts = false;
        board.tick();
      };
    }
    const auto before = gB.port.txBytes;
    const auto start = b.us;
    const int expected = timeout ? kBtTx : kBtOk;
    const int rc = portSend(gB.port, frame, sizeof frame, 1000, TxCancellation::BeforeStartOnly);
    CHECK(rc == expected);
    if (timeout) {
      CHECK(b.us - start >= 1000000 && b.us - start < 1010000);
      CHECK(gB.port.txBytes == before && gB.port.txTimeouts == 1 && !b.mActive);
      CHECK(wire.size() == 4);
    } else {
      CHECK(b.us - start >= 50 && b.us - start < 1000000);
      CHECK(wire.size() == sizeof frame && std::memcmp(wire.data(), frame, sizeof frame) == 0);
      CHECK(gB.port.txBytes == before + sizeof frame);
      CHECK(portSend(gB.port, frame, sizeof frame, 1000, TxCancellation::BeforeStartOnly) == kBtCancelled);
      CHECK(wire.size() == sizeof frame && gB.port.txBytes == before + sizeof frame);
      hw.cancelled = nullptr; // wake: retry the exact retained frame
      b.holdCts = false;
      wire.clear();
      hw.write = [](void *ctx, unsigned win, uint32_t off, uint32_t value, const char *what) {
        static_cast<SleepBoard *>(ctx)->write(win, off, value, what);
      };
      CHECK(portSend(gB.port, frame, sizeof frame, 1000, TxCancellation::BeforeStartOnly) == kBtOk);
      CHECK(wire.size() == sizeof frame && gB.port.txBytes == before + 2 * sizeof frame);
    }
    hw.cancelled = nullptr;
    safeOff(gB, hw, level4Options());
  }
}
