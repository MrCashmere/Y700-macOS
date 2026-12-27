// SPDX-License-Identifier: BSD-2-Clause-Patent
// Origin: https://github.com/lenzhang/UniXNU-xiaomipad8pro commit 3365412ecd7bfe63fd7a7c83e309a25c8bec6119
// Copyright (c) 2026 Leo Zhang.
// Origin: https://github.com/yzddmr6/onepluspad-2pro-macos/commit/613ea5390bfc8c5334b3ec41c4b05c6b2fc2083c
// Origin: https://github.com/yzddmr6/onepluspad-2pro-macos/commit/ae6610131377ea7d7201af7ab36d15968813e029
// Copyright (c) 2026 yzddmr6 and contributors. Adapted to the staged Y700 video tree.
// Drive the staged VT host with the existing vt_contract_host fixtures. No worker or VPU runs.
#include "Sm8750VideoHevcRandomAccess.h"
#include "VideoLoad.h"
#include "VideoStreamState.h"

namespace sm8750video::vtsurface {
struct Caller { vtcontract::Surface layout; };
static bool resolve(void *, uint32_t, Caller &) { CHECK(false); return false; }
static void release(Caller &) {}
}

namespace start_test {
using namespace vtwire;
using native::Frame;
using Bytes = std::vector<uint8_t>;
namespace contract = vtcontract;
using task_t = void *;
using thread_t = void *;
struct IOLock { bool held = false; };
static void IOLockLock(IOLock *l) { CHECK(!l->held); l->held = true; }
static void IOLockUnlock(IOLock *l) { CHECK(l->held); l->held = false; }
static void *IOMalloc(uint32_t n) { return std::malloc(n); }
static void IOFree(void *p, uint32_t) { std::free(p); }
static uint64_t nowMs() { return 1; }
static void IOLog(const char *, ...) {}
namespace erhai_log { static void logf(const char *, const char *, ...) {} }
static unsigned droidvm_vthost_replies, droidvm_vthost_frames_in, opens;
static int sm8750_video_native_open(uint32_t *sid) { *sid = ++opens; return 0; }
static int sm8750_video_native_prepare(uint32_t sid, const codec::Config *cfg) {
  CHECK(sid == opens && codec::nativeAdmitted(*cfg));
  return 0;
}
static int sm8750_video_native_close(uint32_t) { CHECK(false); return 0; }
constexpr int KERN_SUCCESS = 0;
static void worker() { CHECK(false); }
static int kernel_thread_start(void (*)(), void *, thread_t *) { return KERN_SUCCESS; }
static void thread_deallocate(thread_t) {}
struct Session;
static void failure(Session *, uint32_t, int) { CHECK(false); }
#include "VTStart.inc"

static Bytes description(const Bytes &conf, uint32_t codec, unsigned width, unsigned height, bool full) {
  Bytes fds(86);
  put32(fds.data() + 4, codec);
  put32(fds.data() + 32, width << 16 | height);
  appendAtom(fds, caps::findByFourcc(codec)->configAtom, conf.data(), uint32_t(conf.size()));
  if (full) {
    const uint8_t colr[] = {'n','c','l','x',0,1,0,1,0,1,0x80};
    appendAtom(fds, cc("colr"), colr, sizeof colr);
  }
  put32(fds.data(), uint32_t(fds.size()));
  return fds;
}

// Reuse the native id and VT ledger after every rejection. No rejected frame may advance the POC or take a credit.
static void samples(Session &s, const Bytes &conf, const Bytes &au) {
  const auto sid = s.native;
  const auto codec = s.config.format();
  for (bool named : {false, true}) {
    auto submit = [&](const Bytes &fdsc, const Bytes &data, const char *error) {
      const auto msg = frameRequest(data, 1, 1, 0, 72, &fdsc);
      contract::InputReport r;
      const auto accepted = s.frames.accepted, order = s.hevcDecodeOrder;
      const bool submitted = s.nativeInputSubmitted;
      const int rc = queue(&s, msg.data(), uint32_t(msg.size()), 23, r, false, nullptr, 0);
      CHECK(!s.firstError && s.started && s.native == sid && !s.stopping);
      if (error) {
        CHECK(rc == kBadData && !strcmp(r.decision, error));
        CHECK(!s.lock->held && s.frames.accepted == accepted && !s.frames.pending);
        CHECK(s.nativeInputSubmitted == submitted && s.hevcDecodeOrder == order);
        return;
      }
      CHECK(!rc && s.lock->held && s.frames.accepted == accepted + 1 && s.frames.pending == 1);
      if (rc) return;
      IOLockUnlock(s.lock);
      CHECK(s.frames.publish(r.token));
      auto *record = s.frames.nextQueued();
      CHECK(record && record->token == 124);
      if (!record) return;
      auto &input = s.inputs[record - s.frames.frames];
      CHECK(input.size == data.size() + (submitted ? 0 : s.config.parameterBytes()));
      CHECK(codec::normalized(input.bytes, input.size, s.config));
      IOFree(input.bytes, input.allocBytes);
      input = {};
      CHECK(s.frames.retire(r.token));
    };
    const auto padded = sampleFormatBody(conf, false, false, codec, 1920, 1088, named);
    submit(sampleFormatBody(conf, false, false, codec, 1920, 1080, named), au, nullptr);
    for (unsigned height : {1072u, 1082u, 1087u, 1090u, 0u, UINT32_MAX})
      submit(sampleFormatBody(conf, false, false, codec, 1920, height, named), au, "sample-format-change");
    submit(sampleFormatBody(conf, false, false, codec, 1918, 1088, named), au, "sample-format-change");
    submit(sampleFormatBody(conf, true, false, codec, 1920, 1088, named), au, "sample-format-change");
    submit(sampleFormatBody(conf, false, true, codec, 1920, 1088, named), au, "sample-format-change");
    submit(padded, Bytes(au.begin(), au.end() - 1), "sample-not-qualified");
    submit(padded, au, nullptr);
  }
}

static void checkStart(const Bytes &conf, uint32_t codec, unsigned height, uint32_t fmt, bool tiles, bool accept, const Bytes &au = {}) {
  IOLock lock;
  Session s;
  Client client;
  Bytes reply;
  client.transport = &reply;
  client.send = [](void *out, const uint8_t *data, uint32_t n) {
    auto &bytes = *static_cast<Bytes *>(out);
    CHECK(bytes.empty());
    bytes.assign(data, data + n);
    return true;
  };
  s.lock = &lock; s.client = &client; s.selectedCodec = codec;
  s.uuid[0] = 1; s.uuid[15] = 99;
  auto fds = description(conf, codec, 1920, height, fmt == cc("420f") || fmt == cc("xf20"));
  Bytes msg(HeaderBytes + 16 + fds.size());
  Writer w(msg.data(), uint32_t(msg.size()));
  w.header(tiles ? cc("dsts") : cc("dsta"), FlagRequest, s.uuid, 31);
  w.raw(cc(",fds"), cc("=fds"), fds.data(), uint32_t(fds.size()));
  Header h;
  CHECK(w.ok() && header(msg.data(), w.size(), h));
  const auto before = opens;
  const int rc = start(&s, h, msg.data(), w.size(), tiles);
  CHECK(!lock.held);
  if (!accept) {
    CHECK(rc == kUnsupported && opens == before && !s.started && !s.native && reply.empty());
    return;
  }
  if (rc) std::printf("start tiles=%d height=%u rc=%d opens=%u bytes=%zu\n", tiles, height, rc, opens-before, reply.size());
  CHECK(!rc && s.started && s.tiles == tiles && s.native == before + 1);
  if (rc) return;
  CHECK(s.config.s.width == 1920 && s.config.s.height == 1080 && s.config.pixelFormat() == fmt);
  const auto n = uint32_t(reply.size());
  CHECK(header(reply.data(), n, h) && !h.request && !h.flags && !memcmp(h.uuid, s.uuid, 16));
  CHECK(contract::message(reply.data(), n));
  Param p;
  if (tiles) {
    CHECK(h.type == cc("TDsr") && n == 1256);
    for (uint32_t cap : {1024u, 1255u, 1256u}) {
      Bytes guarded(cap + 16, 0xa5);
      Writer writer(guarded.data(), cap);
      Plist plist;
      const bool fits = contract::tileStart(writer, s.uuid, fmt, *caps::findByFourcc(codec), plist);
      CHECK(fits == (cap == n) && writer.ok() == fits && writer.size() <= cap);
      if (fits) CHECK(writer.size() == n && !memcmp(guarded.data(), reply.data(), n));
      for (size_t i = cap; i < guarded.size(); ++i) CHECK(guarded[i] == 0xa5);
    }
    Param t;
    CHECK(param(reply.data(), n, cc(",cba"), p) && p.type == cc("=pls"));
    CHECK(param(reply.data(), n, cc(",tdr"), t) && t.type == cc("=pls"));
    CHECK(n == HeaderBytes + 32 + p.size + t.size);
    if (!p.value || !t.value) return;
    PlistView canvas(p.value, p.size), requirements(t.value, t.size);
    uint64_t count;
    const auto *formats = canvas.body(canvas.key(canvas.top, "PixelFormatType"), 10, count);
    CHECK(count == 1 && canvas.integer(formats[0]) == fmt);
    canvas.body(canvas.key(canvas.top, "IOSurfaceProperties"), 13, count);
    CHECK(!count);
    requirements.body(requirements.top, 13, count);
    CHECK(count == 13 && requirements.integer(requirements.key(requirements.top, "TileWidthPixelAlignment")) == 2);
    CHECK(requirements.integer(requirements.key(requirements.top, "MaximumCanvasRowBytes")) == 2 * contract::kMaxCanvasSide);
    return;
  }
  CHECK(h.type == cc("Dpba") && param(reply.data(), n, cc(",pba"), p) && p.type == cc("=pls"));
  if (!p.value) return;
  PlistView attrs(p.value, p.size);
  CHECK(attrs.integer(attrs.key(attrs.top, "Height")) == 1080);
  CHECK(!au.empty());
  if (!au.empty()) samples(s, conf, au);
}

// VP9 and AV1 have no SPS dimensions. Their container size remains part of the session.
static void containerSize(uint32_t codec, const Bytes &conf) {
  codec::Config cfg;
  CHECK(codec::parseConfig(codec, conf.data(), uint32_t(conf.size()), 1920, 1080, cfg));
  Bytes kv, pair, ext;
  appendAtom(kv, cc("strk"), caps::findByFourcc(codec)->configAtomStr, 4);
  appendAtom(kv, cc("datv"), conf.data(), uint32_t(conf.size()));
  appendAtom(pair, cc("keyv"), kv.data(), uint32_t(kv.size()));
  const auto description = entry(49, cc("dict"), pair);
  appendAtom(ext, cc("dict"), description.data(), uint32_t(description.size()));
  for (uint32_t height : {1080u, 1088u}) {
    const uint32_t dims[] = {1920, height}, media = cc("vide");
    Bytes fdsc;
    appendAtom(fdsc, cc("mdia"), &media, 4);
    appendAtom(fdsc, cc("codc"), &codec, 4);
    appendAtom(fdsc, cc("vdim"), dims, 8);
    appendAtom(fdsc, cc("extn"), ext.data(), uint32_t(ext.size()));
    CHECK(contract::sampleFormat({cc("fdsc"), fdsc.data(), uint32_t(fdsc.size())}, cfg) == (height == 1080));
  }
}

static void run() {
  for (unsigned depth : {8u, 10u}) {
    const hevcfixture::Fixture f(depth);
    const auto fmt = depth == 8 ? cc("420v") : cc("x420");
    checkStart(f.hvcc, cc("hvc1"), 1080, fmt, true, true);
    checkStart(f.hvcc, cc("hvc1"), 1080, depth == 8 ? cc("420f") : cc("xf20"), true, true);
    checkStart(f.hvcc, cc("hvc1"), 1072, fmt, false, false);
    Bytes au;
    hevcfixture::append(au, f.slice());
    checkStart(f.hvcc, cc("hvc1"), 1080, fmt, false, true, au);
    checkStart(f.hvcc, cc("hvc1"), 1088, fmt, false, true, au);
  }
  // AVC Main, progressive 1920 x 1080. The crop is in units of two luma rows.
  auto cropped = [](unsigned rows, unsigned top) {
    BitWriter b;
    b.put(77,8); b.put(0x40,8); b.put(40,8); b.ue(0); b.ue(0); b.ue(0); b.ue(1);
    b.ue(2); b.put(0,1); b.ue(119); b.ue(rows-1); b.put(1,1); b.put(1,1);
    b.put(1,1); b.ue(0); b.ue(0); b.ue(top); b.ue((rows*16-1080)/2-top); b.put(0,1);
    const auto data = avcc(b.nal(0x67), makePps());
    codec::Config parsed;
    CHECK(codec::parseAvc(data.data(), uint32_t(data.size()), parsed) && parsed.s.height == 1080);
    return data;
  };
  // Shifting the top or crossing another macroblock row cannot be explained by bottom padding.
  checkStart(cropped(68, 4), cc("avc1"), 1088, cc("420v"), false, false);
  checkStart(cropped(69, 0), cc("avc1"), 1088, cc("420v"), false, false);
  checkStart(cropped(69, 0), cc("avc1"), 1104, cc("420v"), false, false);
  const auto conf = cropped(68, 0);
  checkStart(conf, cc("avc1"), 1072, cc("420v"), false, false);
  avc::Config cfg;
  CHECK(avc::config(conf.data(), uint32_t(conf.size()), cfg));
  Bytes au;
  appendNal(au, picture(cfg, 2, 0, 0, 0, true));
  checkStart(conf, cc("avc1"), 1080, cc("420v"), false, true, au);
  checkStart(conf, cc("avc1"), 1088, cc("420v"), false, true, au);
  containerSize(cc("vp09"), {1, 0, 0, 0, 0, 51, 0x82, 1, 1, 1, 0, 0});
  containerSize(cc("av01"), {0x81, 0x0d, 0x0c, 0x00, 0x0a, 0x03, 0x11, 0x22, 0x33});
  if (!failures) std::puts("PASS staged TDsr 1256 bytes, SPS dimensions and same-session recovery");
}
}
