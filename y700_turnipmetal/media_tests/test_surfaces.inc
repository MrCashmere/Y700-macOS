// SPDX-License-Identifier: BSD-2-Clause-Patent
// Exercise the actual worker branches with a peer that can refuse a release or have no free RAWs.
namespace surface_test {
static int available = -1, releaseStatus;
static unsigned requeues, releases, emits, requests;
static uint64_t requestToken;
static int sm8750_video_native_raw_free_index(uint32_t) { return available; }
static int sm8750_video_native_raw_requeue(uint32_t, uint32_t index, uint32_t iova, int slot) {
  assert(available >= 0 && index == unsigned(available) && !iova && slot == -1);
  ++requeues;
  return 0;
}
static int sm8750_video_native_frame_release_ext(uint32_t, Frame *frame, uint32_t iova, int slot, bool requeue) {
  ++releases;
  if (frame->zeroCopySlot >= 0) assert(requeue && iova == 0x123000 && slot == frame->zeroCopySlot);
  else assert(!iova && slot == -1);
  *frame = {};
  return releaseStatus;
}
static void failure(Session *s, unsigned, int rc) { assert(rc); s->firstError = rc; }
static bool sendDbuf(Session *s, uint64_t token) {
  assert(!s->lock->held);
  ++requests;
  requestToken = token;
  return true;
}
static void emitFrame(Session *, int err) { assert(!err); ++emits; }
static void emitTile(Session *, unsigned, int err, bool image) { assert(!err && !image); ++emits; }

static void finishNull(Session *s, unsigned flags, int fIdx) {
  do {
#include "Null.inc"
  } while (false);
}
static void fallback(Session *s, int fIdx) {
  do {
#include "Fallback.inc"
  } while (false);
}
static bool supply(Session *s) {
  bool progress = false;
  do {
#include "Supply.inc"
  } while (false);
  return progress;
}
static void close(Session *s) {
#include "ResetSurfaces.inc"
}

static void run() {
  IOLock lock;
  Session s;
  s.lock = &lock;
  s.zcReady = true;
  s.zcRaw[3].active = s.zcRaw[3].direct = true;
  s.zcRaw[3].iova = 0x123000;
  s.zcRaw[3].slot = 2;
  s.frameDbufSent[0] = true;
  s.frame.noOutput = true;
  s.frame.index = 3;
  s.frame.zeroCopySlot = 2;
  finishNull(&s, 1, 0);
  assert(!s.firstError && releases == 1 && emits == 1 && s.spareSurfaces == 1 && s.zcRaw[3].active);
  s.frameDbufSent[0] = false;
  auto *next = s.frames.accept(101);
  assert(next);
  s.inputs[0].dropNoOutput = true;
  assert(!supply(&s) && s.spareSurfaces == 1 && !s.frameDbufSent[0]);
  s.inputs[0].dropNoOutput = false;
  next->flags = 2;
  assert(!supply(&s) && !requeues && s.spareSurfaces == 1);
  available = 1;
  assert(supply(&s) && requeues == 1 && s.spareSurfaces == 1 && !requests);
  assert(s.frames.retire(101));
  available = -1;
  s.frameDbufSent[0] = false;
  assert(s.frames.accept(102) && supply(&s));
  assert(!s.spareSurfaces && s.frameDbufSent[0] && !s.zcDbufPending && !requests);
  assert(!supply(&s) && !lock.held);
  assert(s.frames.accept(103) && !supply(&s));
  available = 1;
  assert(supply(&s) && s.zcDbufPending && requests == 1 && requestToken == 103);
  close(&s);
  assert(!s.zcReady && !s.zcDbufPending && !s.frameDbufSent[0] && !s.frameDbufSent[1]);

  // A single picture with a Dbuf already requested can still need a copy destination.
  Session copy;
  copy.lock = &lock;
  copy.zcRaw[2].active = true;
  copy.currentToken = 201;
  copy.frameDbufSent[0] = true;
  fallback(&copy, 0);
  assert(!copy.firstError && requests == 2 && requestToken == 201 && copy.spareSurfaces == 1);
  close(&copy);
  assert(!copy.spareSurfaces && !lock.held);

  // A missing guest buffer used an internal RAW. No additional surface exists to spend.
  Session internal;
  internal.lock = &lock;
  internal.frameDbufSent[0] = true;
  internal.frame.noOutput = true;
  internal.frame.index = 0;
  finishNull(&internal, 1, 0);
  assert(!internal.spareSurfaces && emits == 2);
  releaseStatus = -5;
  internal.frame.noOutput = true;
  finishNull(&internal, 1, 0);
  assert(internal.firstError == -5 && !internal.spareSurfaces && emits == 2 && releases == 3);
  std::puts("PASS VT damaged RAW requeue, single-use spare, fallback, missing surface and teardown");
}
}
