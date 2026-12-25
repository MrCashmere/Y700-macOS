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
  concurrent ();
  std::puts ("PASS UFS host delivery, ring wrap, nested drain and four workers");
}
