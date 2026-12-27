// SPDX-License-Identifier: BSD-2-Clause-Patent
// Measure the first IRQ lock from the same caller, with inlining off so each
// queue entry has its own frame. The direct call subtracts the probe's frame.
#define main runQueueSuite
#include "tests/async_queue.cpp"
#undef main

namespace {
struct StackPort : FakePort {
  using FakePort::FakePort;
  uintptr_t frame = 0;
  void lockIrq () {
    frame = reinterpret_cast<uintptr_t> (__builtin_frame_address (0));
    FakePort::lockIrq ();
  }
};
} // namespace

int main () {
  FakeMmio mmio;
  StackPort port { mmio };
  UfsSdbQueue<FakeMmio> queue { mmio };
  UfsAsyncEngine<UfsSdbQueue<FakeMmio>, StackPort> engine (queue, port);
  port.lockIrq ();
  const uintptr_t base = port.frame;
  port.unlockIrq ();

  assert (engine.submitDirect (0, 0, 200));
  mmio.db = 0;
  mmio.is = kUfsIrqUtrcs;
  port.frame = 0;
  assert (engine.handleInterrupt () == 1 && port.directWakes[0].woken);
  const uintptr_t irq = base - port.frame;

  CompletionRecord rec;
  assert (engine.submit (0, 0, 200, recordCb, &rec));
  port.frame = 0;
  assert (engine.checkTimeouts (200) == 0 && engine.isRecovering ());
  const uintptr_t timeout = base - port.frame;
  mmio.db = 0;
  assert (engine.finishRecovery (true, true) == 1 && !rec.called);
  port.frame = 0;
  assert (engine.startRecovery ());
  const uintptr_t start = base - port.frame;
  port.frame = 0;
  assert (engine.finishRecovery (false, false) == 0 && rec.called && rec.live);
  const uintptr_t finish = base - port.frame;

  // A full failure batch belongs only to finishRecovery. This is a regression
  // check against the batch size, not an estimate of the kernel's stack limit.
  constexpr size_t batch = sizeof (UfsAsyncCompletion) * kUfsMaxSlots;
  std::printf ("UFS host frames: irq=%zu timeout=%zu start=%zu finish=%zu batch=%zu\n",
               size_t (irq), size_t (timeout), size_t (start), size_t (finish), batch);
  return irq && irq < batch && timeout && timeout < batch && start && start < batch &&
         port.frame && finish >= batch ? 0 : 1;
}
