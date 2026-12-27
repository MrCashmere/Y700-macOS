// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Real decode admission with host memory/lock stubs. No firmware submission.
#include <cassert>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <vector>
#include "Sm8750VideoVTContract.h"
#include "Sm8750VideoHevcRandomAccess.h"
#include "VideoStreamState.h"

namespace sm8750video::vtsurface { struct Caller {}; }
using sm8750video::native::Frame;
namespace contract = sm8750video::vtcontract;
namespace codec = sm8750video::codec;
struct IOLock { bool held = false; };
static void IOLockLock(IOLock *l) { assert(!l->held); l->held = true; }
static void IOLockUnlock(IOLock *l) { assert(l->held); l->held = false; }
static unsigned allocations, droidvm_vthost_frames_in;
static bool failAlloc;
static void *IOMalloc(unsigned bytes) {
  if (failAlloc) return nullptr;
  ++allocations;
  return std::malloc(bytes);
}
static void IOFree(void *p, unsigned) { assert(p && allocations); --allocations; std::free(p); }
static uint64_t nowMs() { return 1; }
#include "Admit.inc"
#include "test_surfaces.inc"

static uint32_t word() {
  uint32_t n;
  assert(std::fread(&n, sizeof n, 1, stdin) == 1);
  return n;
}

static std::vector<uint8_t> bytes() {
  const auto n = word();
  assert(n && n <= contract::kMaxAuBytes);
  std::vector<uint8_t> data(n);
  assert(std::fread(data.data(), 1, n, stdin) == n);
  return data;
}

struct Packet {
  uint32_t pts;
  std::vector<uint8_t> data;
  codec::Picture pic;
};

// Compare the driver's drop decision to composition time, not to a second copy
// of the classifier. All B pictures preceding the requested CRA are RASL here.
static void play(const codec::Config &config, const std::vector<Packet> &stream, unsigned start, FILE *output) {
  Session s;
  IOLock lock;
  s.lock = &lock;
  s.started = true;
  s.config = config;
  sm8750video::vtsurface::Caller canvas;
  unsigned decoded = 0, dropped = 0, rasl = 0;
  bool active = false;
  for (const auto &p : stream) {
    if (!active && p.pts != start) continue;
    contract::InputReport r;
    r.token = p.pts + 1;
    r.flags = 1;
    r.data = p.data.data();
    r.bytes = uint32_t(p.data.size());
    r.picture = p.pic;
    if (!active) {
      assert(start ? p.pic.nalType == 21 : p.pic.idr);
      failAlloc = true;
      assert(admit(&s, r.token, r, canvas) == kNoMemory);
      assert(!lock.held && !s.hevcDecodeOrder && !s.nativeInputSubmitted && !s.frames.pending);
      assert(s.hevcAccess.phase() == sm8750video::hevcra::Phase::WaitingFirstIrap);
      failAlloc = false;
      active = true;
    }
    assert(!admit(&s, r.token, r, canvas) && lock.held);
    IOLockUnlock(s.lock);
    assert(admit(&s, r.token, r, canvas) == kBadState && !lock.held);
    assert(s.frames.pending == 1 && s.frames.publish(r.token));
    auto *record = s.frames.nextQueued();
    assert(record && record->token == uint64_t(r.token));
    auto &input = s.inputs[record - s.frames.frames];
    assert(input.dropNoOutput == (p.pts < start));
    const bool leading = p.pic.nalType == 8 || p.pic.nalType == 9;
    if (leading) ++rasl;
    if (input.dropNoOutput) {
      assert(leading && !input.bytes && !input.size && !input.allocBytes && !allocations);
      ++dropped;
    } else {
      assert(allocations == 1 && input.size == r.bytes + (decoded ? 0 : config.parameterBytes()));
      codec::Picture annex;
      assert(codec::normalized(input.bytes, input.size, config, &annex));
      assert(annex.nalType == p.pic.nalType && annex.pocLsb == p.pic.pocLsb);
      assert(std::fwrite(input.bytes, 1, input.size, output) == input.size);
      IOFree(input.bytes, input.allocBytes);
      ++decoded;
    }
    input = {};
    // Acknowledge the mock guest exactly once, including successful null images.
    auto &c = record->completion;
    assert(c.claimEmit() && !c.claimEmit());
    c.sent(true);
    assert(c.ack() && !c.ack() && s.frames.retire(r.token));
    assert(!s.frames.pending && !allocations && s.frames.inputsEmpty() && s.frames.loansEmpty());
  }
  assert(decoded == 24-start && dropped == (start ? 3u : 0u));
  assert(rasl == (start == 16 ? 3u : 6u));
  assert(s.hevcDecodeOrder == decoded+dropped && s.frames.retired == s.hevcDecodeOrder);
  std::printf("TM03 HEVC seek to %u: %u normalized, %u RASL, %u null images\n", start, decoded, rasl, dropped);
}

using Bytes = std::vector<uint8_t>;
static Bytes atom(uint32_t type, const Bytes &body) {
  Bytes result(8);
  vtwire::put32(result.data(), uint32_t(8 + body.size()));
  vtwire::put32(result.data() + 4, type);
  result.insert(result.end(), body.begin(), body.end());
  return result;
}

enum class Reset { Named, Serialized, False, Truncated, Index, Other, Duplicate };

static Bytes request(const Packet &packet, unsigned token, Reset reset) {
  using namespace vtwire;
  const char *name = reset == Reset::Other ? "ResumeOutput" : "ResetDecoderBeforeDecoding";
  Bytes key(name, name + std::strlen(name));
  if (reset == Reset::Serialized) {
    Plist p;
    key.resize(128);
    key.resize(p.write(p.string(name), key.data(), uint32_t(key.size())));
  }
  auto pair = reset == Reset::Index ? atom(cc("idxk"), {10, 0}) : atom(cc("strk"), key);
  Plist plist;
  Bytes boolean(128);
  boolean.resize(plist.write(plist.boolean(reset != Reset::False), boolean.data(), uint32_t(boolean.size())));
  if (reset == Reset::Truncated) boolean.resize(9);
  const auto value = atom(cc("bulv"), boolean);
  pair.insert(pair.end(), value.begin(), value.end());
  const auto entry = atom(cc("keyv"), pair);
  Bytes dict = entry;
  if (reset == Reset::Duplicate) dict.insert(dict.end(), entry.begin(), entry.end());
  auto body = atom(cc("satt"), atom(cc("dict"), dict));
  const auto data = atom(cc("sdat"), packet.data);
  body.insert(body.end(), data.begin(), data.end());
  auto payload = atom(cc("sbuf"), body);
  Bytes result(payload.size() + 128);
  Writer w(result.data(), uint32_t(result.size()));
  uint8_t uuid[16]{};
  w.header(cc("dfrm"), FlagRequest, uuid, token);
  w.s64(cc(",frm"), token);
  w.u32(cc(",dfl"), 1);
  w.raw(cc(",sbf"), cc("=sbf"), payload.data(), uint32_t(payload.size()));
  assert(w.ok());
  result.resize(w.size());
  return result;
}

static void jumps(const codec::Config &cfg, const std::vector<Packet> &stream, FILE *output) {
  Session s;
  IOLock lock;
  s.lock = &lock;
  s.config = cfg;
  s.started = true;
  sm8750video::vtsurface::Caller canvas;
  unsigned token = 0;
  auto submit = [&](const Packet &p, Reset reset, bool restart, bool drop, bool save) {
    auto msg = request(p, ++token, reset);
    contract::InputReport r;
    assert(contract::inputRequest(msg.data(), uint32_t(msg.size()), r, &cfg) && r.token == token);
    const auto prior = s.hevcDecodeOrder;
    if (restart) {
      failAlloc = true;
      assert(admit(&s, token, r, canvas) == kNoMemory && !lock.held);
      failAlloc = false;
      assert(!s.frames.pending && prior == s.hevcDecodeOrder && !allocations);
    }
    assert(!admit(&s, token, r, canvas) && lock.held);
    IOLockUnlock(&lock);
    assert(s.frames.publish(token) && s.frames.pending == 1);
    auto *record = s.frames.nextQueued();
    assert(record && record->token == token && s.hevcDecodeOrder == prior + 1);
    auto &input = s.inputs[record - s.frames.frames];
    assert(input.dropNoOutput == drop);
    if (drop) {
      assert(!allocations && !input.bytes && !input.size);
    } else {
      codec::Picture pic;
      assert(allocations == 1 && codec::normalized(input.bytes, input.size, cfg, &pic));
      assert(pic.nalType == (restart ? 16u : p.pic.nalType) && pic.pocLsb == p.pic.pocLsb);
      if (save) assert(std::fwrite(input.bytes, 1, input.size, output) == input.size);
      IOFree(input.bytes, input.allocBytes);
    }
    input = {};
    auto &done = record->completion;
    assert(done.claimEmit() && !done.claimEmit());
    done.sent(true);
    assert(done.ack() && !done.ack() && s.frames.retire(token));
    assert(!s.frames.pending && !allocations && !s.firstError && s.started);
  };
  submit(stream.front(), Reset::Named, false, false, false); // IDR is never rewritten
  for (auto reset : {Reset::False, Reset::Other, Reset::Truncated, Reset::Duplicate, Reset::Index}) {
    for (const auto &p : stream) if (p.pts == 8) submit(p, reset, false, false, false);
  }
  // Standalone software decode of the first seek needs the session's already-submitted parameter sets.
  assert(std::fwrite(cfg.hevc.sets, 1, cfg.parameterBytes(), output) == cfg.parameterBytes());
  for (unsigned i = 0; i < 20; ++i) {
    const unsigned pos = i % 2 ? 16 : 8;
    bool entered = false;
    unsigned dropped = 0;
    for (const auto &p : stream) {
      if (!entered && p.pts != pos) continue;
      const bool start = !entered;
      entered = true;
      const bool drop = p.pts < pos;
      if (drop) { assert(p.pic.nalType == 8 || p.pic.nalType == 9); ++dropped; }
      submit(p, start ? (i % 2 ? Reset::Serialized : Reset::Named) : Reset::False, start, drop, i == 0);
    }
    assert(entered && dropped == 3 && s.frames.retired == token);
  }
  s.stopping = true;
  auto msg = request(stream.front(), ++token, Reset::Named);
  contract::InputReport r;
  assert(contract::inputRequest(msg.data(), uint32_t(msg.size()), r, &cfg));
  assert(admit(&s, token, r, canvas) == kBadState && !lock.held && !s.frames.pending && !allocations);
  std::puts("PASS TM03 one session, 20 named CRA resets, 60 RASL null replies, cancelled input refused");
}

int main(int argc, char **argv) {
  assert(argc == 6);
  surface_test::run();
  const auto avc = bytes(), high10 = bytes(), hevc = bytes();
  codec::Config cfg;
  assert(codec::parseAvc(avc.data(), uint32_t(avc.size()), cfg) && codec::nativeAdmitted(cfg));
  assert(cfg.depth == 8 && cfg.s.width == 854 && cfg.s.height == 480);
  assert(high10.at(1) == 110 && !codec::parseAvc(high10.data(), uint32_t(high10.size()), cfg));
  assert(codec::parseHevc(hevc.data(), uint32_t(hevc.size()), cfg) && codec::nativeAdmitted(cfg));
  assert(cfg.depth == 8 && cfg.s.width == 854 && cfg.s.height == 480);
  std::puts("TM03 admits AVC8/HEVC8 formats and refuses unsupported AVC High10");
  const auto hvcc = bytes();
  assert(codec::parseHevc(hvcc.data(), uint32_t(hvcc.size()), cfg) && codec::nativeAdmitted(cfg));
  assert(cfg.depth == 10 && cfg.s.profile == 2 && cfg.s.width == 3840 && cfg.s.height == 2160);
  std::vector<Packet> stream;
  for (unsigned i = 0; i < 24; ++i) {
    Packet packet{word(), bytes(), {}};
    auto size = uint32_t(packet.data.size());
    assert(!codec::accessUnit(packet.data.data(), size-1, cfg));
    assert(codec::accessUnit(packet.data.data(), size, cfg, &packet.pic));
    assert(packet.pic.hasPoc && packet.pic.pocLsb == packet.pts);
    stream.push_back(std::move(packet));
  }
  assert(std::getchar() == EOF);
  for (unsigned start : {0u, 8u, 16u, 8u}) {
    FILE *out = std::fopen(*++argv, "wbx");
    assert(out);
    play(cfg, stream, start, out);
    assert(std::fclose(out) == 0);
  }
  FILE *out = std::fopen(*++argv, "wbx");
  assert(out);
  jumps(cfg, stream, out);
  assert(std::fclose(out) == 0);
}
