// SPDX-License-Identifier: BSD-2-Clause-Patent
// Reuse the pinned queue fixture and run the full upstream suite in both arms.
#define main runQueueSuite
#include "tests/async_queue.cpp"
#undef main

namespace {
struct CountedPort : FakePort {
  using FakePort::FakePort;
  unsigned locks = 0;
  void lockIrq () {
    FakePort::lockIrq ();
    ++locks;
  }
};

struct Fixture {
  FakeMmio mmio;
  CountedPort port { mmio };
  UfsSdbQueue<FakeMmio> queue { mmio };
  UfsAsyncEngine<UfsSdbQueue<FakeMmio>, CountedPort> engine { queue, port };

  void complete (unsigned slot) {
    const uint32_t bit = 1U << slot;
    assert (mmio.db.fetch_and (~bit) & bit);
    mmio.is |= kUfsIrqUtrcs;
    assert (engine.handleInterrupt () == 1);
  }
};

void measure (unsigned depth) {
  Fixture f;
  constexpr unsigned turns = 128;
  unsigned locks = 0;
  for (unsigned turn = 0; turn < turns; ++turn) {
    CompletionRecord rec[16] {};
    gOrder.clear ();
    for (unsigned slot = 0; slot < depth; ++slot) {
      rec[slot].id = slot;
      f.port.ocs[slot] = (slot + turn) % 7 == 0 ? 1 : 0;
      assert (f.engine.submit (slot, slot, 1000, recordCb, &rec[slot]));
    }
    for (unsigned i = depth; i; --i) f.complete (i - 1);
    assert (gOrder.empty ());
    ++f.port.clockTick;
    const unsigned before = f.port.locks;
    assert (f.engine.drainCompletions () == depth);
    locks += f.port.locks - before;
    assert (gOrder.size () == depth);
    for (unsigned i = 0; i < depth; ++i) {
      assert (gOrder[i] == depth - 1 - i);
      assert (rec[i].called && !rec[i].live && rec[i].ocs == f.port.ocs[i]);
      assert (rec[i].status == (rec[i].ocs ? kUfsAsyncIoError : kUfsAsyncOk));
    }
  }
  assert (f.engine.irq2cbCount == turns * depth && f.engine.irq2cbTicks == turns * depth);
  assert (f.engine.drainCompletions () == 0 && !f.engine.outstandingMask ());
  assert (locks == turns * (depth + (USE_HINT ? 0 : 1)));
  std::printf ("ready=%u drains=%u callbacks=%u delivery_locks=%u\n", depth, turns, turns * depth, locks);
}

// A callback can recycle its slot and trigger another IRQ while unlocked.
// A nested drain must still see the next item, never a private prefetched batch.
void reenter () {
  Fixture f;
  gOrder.clear ();
  CompletionRecord second { 1 }, third { 2 };
  std::function<void ()> first = [&] {
    assert (f.port.irqOwner.load () != std::this_thread::get_id ());
    gOrder.push_back (0);
    assert (f.engine.drainCompletions () == 1 && second.called);
    assert (f.engine.submit (0, 0, 1000, recordCb, &third));
    f.complete (0);
    assert (!third.called);
  };
  auto cb = [] (void *ctx, int status, uint32_t ocs, bool live) {
    assert (status == kUfsAsyncOk && !ocs && !live);
    (*static_cast<std::function<void ()> *> (ctx)) ();
  };
  assert (f.engine.submit (0, 0, 1000, cb, &first));
  assert (f.engine.submit (1, 1, 1000, recordCb, &second));
  f.complete (0);
  f.complete (1);
  assert (f.engine.drainCompletions () == 2 && third.called);
  assert ((gOrder == std::vector<unsigned> { 0, 1, 2 }));
  assert (!f.engine.drainCompletions ());
}

// A new recovery can finish after the previous one unlocked but before its
// last failed callback returns. Neither batch may borrow the other's storage.
void overlappingRecoveries () {
  Fixture f;
  auto &engine = f.engine;
  gOrder.clear ();
  CompletionRecord last { 1 }, ready { 4 };
  CompletionRecord next[kUfsMaxSlots] {};
  std::function<void ()> first = [&] {
    assert (f.port.irqOwner.load () != std::this_thread::get_id ());
    assert (!engine.isRecovering () && !engine.isDown () && !last.called);
    const auto &wake = f.port.directWakes[2];
    assert (wake.woken && wake.status == kUfsAsyncFatal && wake.ocs == kUfsOcsInvalid && !wake.live);
    assert (f.mmio.db == (1U << 3) && f.port.prepared[3] == 1);
    std::thread other ([&] {
      assert (engine.submit (0, 0, 200, recordCb, &next[0]));
      assert (engine.checkTimeouts (200) == 0 && engine.isRecovering ());
      // Leave slots 1, 2 and 4 with their original owners. Only 0 and 3
      // have rung in this batch, so only their DMA may still be live.
      for (unsigned i = 5; i < kUfsMaxSlots - 1; ++i)
        assert (engine.submit (i, i, 500, recordCb, &next[i]));
      assert (engine.finishRecovery (false, false) == 0 && engine.isDown ());
    });
    other.join ();
    assert (!last.called && !ready.called);
  };
  auto callback = [] (void *ctx, int status, uint32_t ocs, bool live) {
    assert (status == kUfsAsyncFatal && ocs == kUfsOcsInvalid && !live);
    (*static_cast<std::function<void ()> *> (ctx)) ();
  };
  assert (engine.submit (0, 0, 500, callback, &first));
  assert (engine.submit (1, 1, 500, recordCb, &last));
  assert (engine.submitDirect (2, 2, 500));
  for (unsigned i = 0; i < kUfsRequeueMax; ++i) {
    assert (engine.startRecovery ());
    f.mmio.db = 0;
    assert (engine.finishRecovery (true, true) == 3 && gOrder.empty ());
  }
  assert (engine.submit (3, 3, 500, recordCb, &next[3]));
  assert (engine.submit (4, 4, 500, recordCb, &ready));
  f.mmio.db &= ~(1U << 4);
  assert (engine.startRecovery () && !ready.called);
  f.mmio.db = 0;
  assert (engine.finishRecovery (true, true) == 1);
  assert (last.called && last.status == kUfsAsyncFatal && last.ocs == kUfsOcsInvalid && !last.live);
  assert (gOrder.back () == last.id && !ready.called && f.port.deliveryScheduled == 1);
  for (unsigned i = 0; i < kUfsMaxSlots - 1; ++i) {
    if (i == 1 || i == 2 || i == 4) continue;
    const bool rung = i == 0 || i == 3;
    assert (next[i].called && next[i].ocs == kUfsOcsInvalid && next[i].live == rung);
    assert (next[i].status == (rung ? kUfsAsyncTimeout : kUfsAsyncFatal));
  }
  assert (engine.drainCompletions () == 1 && ready.called && ready.status == kUfsAsyncOk && !ready.live);
  assert (!engine.drainCompletions () && !engine.outstandingMask () && !engine.startRecovery ());
}

void concurrent () {
  Fixture f;
  constexpr unsigned workers = 4;
  for (unsigned turn = 0; turn < 32; ++turn) {
    std::atomic<unsigned> entered { 0 }, delivered { 0 };
    std::atomic<bool> release { false };
    struct Call {
      std::atomic<bool> seen { false };
      std::function<void ()> body;
    } calls[31];
    auto callback = [] (void *ctx, int status, uint32_t ocs, bool live) {
      auto &call = *static_cast<Call *> (ctx);
      assert (!call.seen.exchange (true) && status == kUfsAsyncOk && !ocs && !live);
      call.body ();
    };
    for (unsigned slot = 0; slot < 31; ++slot) {
      calls[slot].body = [&] {
        assert (f.port.irqOwner.load () != std::this_thread::get_id ());
        ++entered;
        while (!release.load ()) std::this_thread::yield ();
      };
      assert (f.engine.submit (slot, slot, 1000, callback, &calls[slot]));
    }
    for (unsigned i = 0; i < workers; ++i) f.complete (i);
    std::thread threads[workers];
    for (auto &thread : threads)
      thread = std::thread ([&] { delivered += f.engine.drainCompletions (); });
    while (entered.load () < workers) std::this_thread::yield ();
    // Refill the empty ring while all four workers are still in callbacks.
    for (unsigned i = workers; i < 31; ++i) f.complete (i);
    release = true;
    for (auto &thread : threads) thread.join ();
    assert (entered == 31 && delivered == 31 && !f.engine.drainCompletions ());
    for (auto &call : calls) assert (call.seen);
  }
}
} // namespace

int main () {
  if (runQueueSuite ()) return 1;
  measure (1);
  measure (16);
  reenter ();
  overlappingRecoveries ();
  concurrent ();
  std::puts ("PASS UFS host delivery, ring wrap, nested drain, overlapping recoveries and four workers");
}
