// SPDX-License-Identifier: BSD-2-Clause-Patent
// In-process model of the paired clients and camera worker. No IOKit calls.
#include "model.h"
#include "ErhaiCameraIsp.h"
#include <cassert>
#include <array>
#include <vector>

namespace old {
#include "../../y700-macos/drivers/soc/camera/Sm8750CameraABI.h"
}
#define SAME(T) static_assert(sizeof(T) == sizeof(old::T) && alignof(T) == alignof(old::T))
#define OFFSET(T, F) static_assert(offsetof(T, F) == offsetof(old::T, F))
SAME(Sm8750CameraLiveStartArgs);
SAME(Sm8750CameraLiveReleaseArgs);
SAME(Sm8750CameraLiveFrame);
SAME(Sm8750CameraLiveStatus);
OFFSET(Sm8750CameraLiveStartArgs, sensor);
OFFSET(Sm8750CameraLiveReleaseArgs, sequence);
OFFSET(Sm8750CameraLiveFrame, black);
OFFSET(Sm8750CameraLiveFrame, sequence);
OFFSET(Sm8750CameraLiveFrame, drops);
OFFSET(Sm8750CameraLiveStatus, produced);
OFFSET(Sm8750CameraLiveStatus, paced);
static_assert(kSm8750CameraLiveSetFocus == 7 && kSm8750CameraLiveFocusInfo == 8 && kSm8750CameraReadEeprom == 9);
static_assert(sizeof(Sm8750CameraFocusSetArgs) == 12 && sizeof(Sm8750CameraFocusInfo) == 40);
static_assert(sizeof(Sm8750CameraEepromReadArgs) == 20 && sizeof(Sm8750CameraEepromReadReply) == 2080);
static_assert(unsigned(kY700RearCalBytes) == ERHAI_CAL_REAR_MIN_BYTES &&
              unsigned(kY700FrontCalBytes) == ERHAI_CAL_FRONT_MIN_BYTES);

struct Connection {
  unsigned sensor;
  EldenOptics optics{};
  unsigned reads = 0, moves = 0;
  bool corruptReply = false;
};
using io_connect_t = Connection *;
static int IOConnectCallStructMethod(Connection *c, unsigned method, const void *input, size_t length,
                                     void *output, size_t *size) {
  auto &o = c->optics;
  if (method == kSm8750CameraLiveFocusInfo) {
    assert(!input && !length && output && *size == sizeof o.focus);
    memcpy(output, &o.focus, *size);
    return 0;
  }
  if (method == kSm8750CameraLiveSetFocus) {
    assert(input && length == sizeof(Sm8750CameraFocusSetArgs) && !output && !size);
    ++c->moves;
    return !o.request(*static_cast<const Sm8750CameraFocusSetArgs *>(input));
  }
  assert(method == kSm8750CameraReadEeprom && length == sizeof(Sm8750CameraEepromReadArgs));
  assert(output && *size == sizeof(Sm8750CameraEepromReadReply));
  auto &rep = *static_cast<Sm8750CameraEepromReadReply *>(output);
  ++c->reads;
  if (!o.snapshot(c->sensor, *static_cast<const Sm8750CameraEepromReadArgs *>(input), rep)) return -1;
  if (c->corruptReply && rep.offset) ++rep.offset;
  return 0;
}
#include <EldenCapture.h>

static void be(uint8_t *p, unsigned x) {
  p[0] = x >> 8;
  p[1] = x;
}

// Generate all calibration bytes in memory. One asymmetric corner tests LSC rotation.
static void synthetic(uint8_t *p, bool rear) {
  if (rear) {
    p[0] = 1;
    be(p + 0x25, erhaiCalCrc16Buypass(p, 0x25));
    be(p + 0x27, 125);
    be(p + 0x29, 800 << 6);
    be(p + 0x2b, 9000);
    be(p + 0x2d, 400 << 6);
    be(p + 0x3f, erhaiCalCrc16Buypass(p + 0x27, 24));
    for (auto addr : {0x53, 0x61}) {
      be(p + addr, 8192);
      be(p + addr + 2, 12288);
      be(p + addr + 4, 16384);
    }
    be(p + 0x6c, erhaiCalCrc16Buypass(p + 0x41, 0x2b));
  } else {
    p[0] = p[0x1f] = p[0x795] = 1;
    p[0x1e] = erhaiCalSumMod255(p + 1, 0x1d);
    for (auto addr : {0x20, 0x26}) {
      be(p + addr, 512);
      be(p + addr + 2, 768);
      be(p + addr + 4, 1024);
    }
    p[0x3c] = erhaiCalSumMod255(p + 0x20, 28);
  }
  uint8_t *grid = p + (rear ? 0xf7 : 0x796);
  for (unsigned i = 0; i < ERHAI_CAL_LSC_N; ++i)
    for (unsigned ch = 0; ch < 4; ++ch)
      be(grid + 2 * (rear ? i + ch * ERHAI_CAL_LSC_N : i * 4 + ch), i ? 960 : 320);
  if (rear) be(grid + 1768, erhaiCalCrc16Buypass(grid, 1768));
  else {
    p[0xe7e] = erhaiCalSumMod255(grid, 1768);
    p[0xe7f] = erhaiCalSumMod255(p, 0xe7f);
  }
}

static void render(const ErhaiCameraCalibration *cal, bool rear) {
  constexpr unsigned w = 64, h = 48;
  uint16_t lin[w * h];
  uint8_t raw[w * h * 5 / 4], bgra[w * h * 4], y[w * h], uv[w * h / 2];
  memset(raw, 42, sizeof raw);
  for (bool yuv : {true, false}) for (bool rotated : {false, true}) {
    auto run = [&](const ErhaiCameraCalibration *data) {
      ErhaiIspAwbState awb{};
      assert(!erhaiIspRenderCal(raw, sizeof raw, w, h, w * 5 / 4, rear ? 1 : 0, 64, rotated, data,
             lin, w * h, &awb, 1.f, nullptr, yuv, yuv ? y : bgra, yuv ? w : 4 * w, uv, w, w, h));
      return yuv ? int(y[0]) - y[w * h - 1] : int(bgra[1]) - bgra[sizeof bgra - 3];
    };
    assert(abs(run(nullptr)) < 4);
    assert((rotated ? -1 : 1) * run(cal) > 5);
  }
}

static void colors(unsigned bayer) {
  constexpr unsigned w=64, h=48;
  uint8_t raw[w*h*5/4]{}, out[w*h*4]{}, uv[w*h/2]{};
  uint16_t linear[w*h];
  for (unsigned y=0;y<h;++y) for (unsigned x=0;x<w;++x) {
    const unsigned phase=(((y&1u)<<1)|(x&1u))^bayer;
    const unsigned red=x<w/2 ? 130 : 28, blue=x<w/2 ? 28 : 130;
    raw[(y*w+x)/4*5+x%4]=phase==0 ? red : phase==3 ? blue : 70;
  }
  for (bool flip : {false,true}) for (bool yuv : {false,true}) {
    ErhaiIspAwbState awb{1.f,1.f,1.f,1};
    assert(!erhaiIspRenderCal(raw,sizeof raw,w,h,w*5/4,bayer,64,flip,nullptr,
        linear,w*h,&awb,1.f,nullptr,yuv,out,yuv?w:w*4,uv,w,w,h));
    for (unsigned x : {w/4,3*w/4}) {
      const bool red=(x<w/2)!=flip;
      const auto *p=yuv ? uv+w*h/4+x : out+4*(w*h/2+x);
      const int difference=int(p[yuv?1:2])-p[0];
      assert((red ? difference : -difference)>20);
    }
  }
  puts("PASS asymmetric RAW10 red and blue fields, no extra mirror in BGRA or 420v");
}

// Compare both views with the former score on an explicitly reversed
// copy. Use an asymmetric scene and opposite Bayer rows to detect a shift.
static void focusRegion(unsigned w, unsigned h) {
  const size_t n = size_t(w) * h;
  std::vector<uint16_t> raw(n), flipped(n);
  for (size_t i=0; i<n; ++i)
    raw[i]=flipped[n-1-i]=(i/w)&1 ? 90 : (i*257 + (i/w)*47 + i/7) % 1024;
  const unsigned rw=w*3/10 & ~1u, rh=h*3/10 & ~1u;
  uint32_t luma=0;
  const auto score=erhaiIspFocusScoreLinearScalar(flipped.data(),w,h,(w-rw)/2 & ~1u,(h-rh)/2 & ~1u,
                                                  rw,rh,6,&luma);
  assert(!score);
  for (bool rotate : {false,true}) {
    uint32_t actual=0;
    assert(erhaiIspFocusScoreCenter(rotate ? flipped.data() : raw.data(),w,h,rotate,&actual)==score);
    assert(actual==luma);
  }
  for (size_t i=0; i<n; ++i) raw[i]=flipped[n-1-i]=(i*71+i/13+i/w*1021)%1024;
  const auto before=erhaiIspFocusScoreLinearScalar(flipped.data(),w,h,(w-rw)/2 & ~1u,(h-rh)/2 & ~1u,
                                                   rw,rh,6,&luma);
  uint32_t after=0;
  assert(erhaiIspFocusScoreCenter(raw.data(),w,h,0,&after)==before && after==luma);
}

// Regression inputs from the failure class of upstream 44e6099 and 91f89dd.
// GT9764 uses integer scores. Zero neighbours remain valid, even at full scale.
static void focusPeaks() {
  ErhaiAfController af{};
  erhaiAfInit(&af,320,880,3);
  af.fineStep=16;
  af.fineCount=3;
  af.fineDacs[0]=496; af.fineDacs[1]=512; af.fineDacs[2]=528;
  const auto peak=[&](uint64_t left,uint64_t mid,uint64_t right) {
    af.fineScores[0]=left; af.fineScores[1]=mid; af.fineScores[2]=right;
    return erhaiAfFinalizeFinePeak(&af);
  };
  assert(peak(0,0,0)==496 && peak(0,100,0)==512);
  assert(peak(0,100,60)==515 && peak(60,100,0)==509);
  assert(peak(0,UINT64_MAX,0)==512 && peak(UINT64_MAX,0,0)==496);
  assert(peak(0,0,UINT64_MAX)==528);
  // Ties settle deterministically, and interpolation never passes a half step.
  for (unsigned left=0;left<64;left++) for (unsigned right=0;right<=64;right++) {
    const uint16_t dac=peak(left,64,right);
    assert(dac>=504 && dac<=520);
    assert(left==right ? dac==512 : (left<right ? dac>=512 : dac<=512));
    assert(peak(uint64_t(left)<<56,64ull<<56,uint64_t(right)<<56)==dac);
  }
  af.phase=kErhaiAfFineClimb; af.sweepStep=af.fineStep;
  af.fineCount=2;
  af.fineScores[0]=0; af.fineScores[1]=100;
  af.bestScore=100; af.curDac=af.sweepEnd=528; af.settleRemain=0;
  uint16_t command=0;
  assert(erhaiAfUpdate(&af,60,100,&command)==1 && command==515);
  assert(af.phase==kErhaiAfLocked && af.bestDac==515 && af.lockCount==1);
  const auto settle=af.settleRemain;
  assert(settle==3 && !erhaiAfUpdate(&af,UINT64_MAX,0,&command));
  assert(af.settleRemain==settle-1 && af.curDac==515 && af.lockCount==1);
  puts("PASS 4160 integer focus brackets, zero neighbours, 64-bit scores and lens settle");
}

static void focusRotation() {
  for (unsigned w=8;w<=88;w+=4) for (unsigned h=8;h<=90;h+=2) focusRegion(w,h);
  focusRegion(4080,3072);
  Connection fixed{kSm8750CameraRear}, moving{kSm8750CameraRear};
  EldenCapture a{},b{};
  for (auto *c : {&fixed,&moving}) {
    auto &focus=c->optics.focus;
    focus.version=kSm8750CameraLiveVersion;
    focus.supported=focus.enabled=1;
    focus.curDac=focus.targetDac=512;
    focus.maxDac=kSm8750CameraFocusDacMax;
  }
  a.focusing=b.focusing=1;
  erhaiAfInit(&a.af,320,880,3);
  b.af=a.af;
  Sm8750CameraLiveFrame f{};
  f.sensor=kSm8750CameraRear; f.width=64; f.height=48;
  uint16_t lin[64*48], reverse[64*48];
  unsigned delayed=0;
  for (unsigned frame=0;frame<240;++frame) {
    for (unsigned i=0;i<64*48;++i)
      lin[i]=reverse[64*48-1-i]=(i/64)&1 ? (i*139+i/5+frame/80*213)%1016 : 80;
    const bool rotated=(frame/15)%2;
    eldenFocus(&a,&fixed,&f,reverse,1);
    eldenFocus(&b,&moving,&f,rotated ? reverse : lin,rotated);
    assert(a.focusing && b.focusing && a.pending==b.pending && a.moves==b.moves);
    assert(!memcmp(&a.af,&b.af,sizeof(a.af)));
    assert(fixed.moves==moving.moves && fixed.optics.pending==moving.optics.pending);
    assert(fixed.optics.focus.targetDac==moving.optics.focus.targetDac);
    if (!fixed.optics.pending) continue;
    if (!(frame%3)) { ++delayed; continue; }
    for (auto *c : {&fixed,&moving}) {
      c->optics.focus.curDac=c->optics.focus.targetDac;
      ++c->optics.focus.moveCount;
      c->optics.pending=false;
    }
  }
  assert(fixed.moves>1 && delayed && a.af.lockCount);
  puts("PASS 883 focus ROIs, 240 alternating frames, identical DAC requests, luma, scores and delayed acknowledgements");
}

static void scenario(bool rear, bool nack = false, bool missingLens = false) {
  Rig r;
  auto &slave = rear ? r.b.rearSlave : r.b.frontSlave;
  std::array<uint8_t, kY700FrontCalBytes> raw{};
  synthetic(raw.data(), rear);
  slave.eeprom = raw.data();
  slave.noLens = missingLens;
  slave.limit = nack ? 64 : rear ? kY700RearCalBytes : kY700FrontCalBytes;
  Connection c{rear ? kSm8750CameraRear : kSm8750CameraFront};
  auto &o = c.optics;
  Session<TestOps> s(r.ops, PowerOptions{});
  Survey survey = r.survey();
  assert(s.begin(rear ? Sensor::rear : Sensor::front, r.loader, r.pmic, r.so, survey));
  assert(s.configureSensor(true));
  o.prepare(s, r.ops, rear);
  assert(slave.reads == slave.limit);
  EldenCapture client{};
  assert(!eldenBegin(&client, &c, c.sensor) && !c.reads);
  client.requested = 1;
  auto cal = eldenBegin(&client, &c, c.sensor);
  assert(client.focusing == (rear && !missingLens));
  if (nack) {
    assert(!cal && !o.length && !memcmp(o.bytes, std::array<uint8_t, kY700FrontCalBytes>{}.data(), sizeof o.bytes));
    assert(client.af.infDac == 320 && client.af.macroDac == 704);
  } else {
    assert(cal && cal->valid && cal->awb.valid && cal->lsc.valid && cal->af.valid == rear);
    assert(cal == eldenBegin(&client, &c, c.sensor) && c.reads == (rear ? 1u : 2u));
    render(cal, rear);
    Sm8750CameraEepromReadReply rep{};
    for (unsigned offset : {o.length, UINT32_MAX})
      assert(!o.snapshot(c.sensor, {2, c.sensor, offset, 1, kY700EepromLive}, rep));
    assert(!o.snapshot(c.sensor, {2, c.sensor, 0, 2049, kY700EepromLive}, rep));
    assert(!o.snapshot(c.sensor, {2, c.sensor, 0, 1, 1}, rep));
    assert(!o.snapshot(c.sensor, {2, 99, 0, 1, kY700EepromLive}, rep));
    if (!rear) {
      c.corruptReply = true;
      EldenCapture invalid{};
      invalid.requested = 1;
      assert(!eldenBegin(&invalid, &c, c.sensor));
      c.corruptReply = false;
    }
    o.bytes[rear ? 0x29 : 0x47] ^= 1;
    EldenCapture corrupt{};
    corrupt.requested = 1;
    auto recovered = eldenBegin(&corrupt, &c, c.sensor);
    if (rear) assert(recovered && !recovered->af.valid && recovered->lsc.valid);
    else assert(!recovered);
  }
  assert(!o.request({2, 1024, 0}) && !o.request({2, 100, 1}) && !o.request({1, 100, 0}));
  if (rear && !missingLens && !nack) {
    assert(client.af.infDac == 320 && client.af.macroDac == 880);
    Sm8750CameraLiveFrame f{};
    f.sensor = c.sensor;
    f.width = f.height = 64;
    uint16_t lin[64 * 64];
    for (unsigned frame = 0; frame < 160 && (client.af.phase != kErhaiAfLocked || o.pending); ++frame) {
      const int diff = int(o.focus.curDac) - 780;
      const int contrast = 450 * 4096 / (4096 + diff * diff);
      for (unsigned i = 0; i < 64 * 64; ++i) lin[i] = (i & 4) ? 480 + contrast : 480 - contrast;
      eldenFocus(&client, &c, &f, lin, 1);
      if (o.pending) {
        assert(!o.request({2, 100, 0}));
        unsigned before = c.moves;
        eldenFocus(&client, &c, &f, lin, 1);
        assert(c.moves == before && o.move(s, r.ops));
        assert((slave.vcmRegs[3] << 8 | slave.vcmRegs[4]) == int(o.focus.curDac));
      }
    }
    assert(client.af.phase == kErhaiAfLocked && abs(int(o.focus.curDac) - 780) <= 10);
    std::fill_n(lin, 64 * 64, 120);
    for (unsigned i = 0; i < 30 && !o.pending; ++i) eldenFocus(&client, &c, &f, lin, 1);
    assert(o.pending && client.af.phase == kErhaiAfCoarseSweep);
    slave.noLens = true;
    assert(!o.move(s, r.ops) && o.focus.i2cErrors == 1 && !o.focus.enabled);
    slave.noLens = false;
  } else if (!rear || missingLens) assert(!o.request({2, 512, 0}));
  s.end();
  assert(s.result().cleanOff && !pmicRegs[14]);
  verify(r.b);
}

static void liveStream(bool loseLens = false) {
  Rig r;
  std::array<uint8_t, kY700RearCalBytes> raw{};
  synthetic(raw.data(), true);
  r.b.rearSlave.eeprom = raw.data();
  r.b.rearSlave.limit = raw.size();
  r.b.framePadded = r.b.strictWmOff = true;
  r.ops.liveLimit = 3;
  EldenOptics optics{};
  StreamOptions opt;
  opt.live = true;
  opt.optics = &optics;
  opt.pollUs = 2000;
  auto survey = r.survey();
  Session<TestOps> session(r.ops, PowerOptions{});
  Stream<TestOps> stream(r.ops, session, opt);
  FrameLayout layout;
  assert(frameLayout(4080, 3072, layout));
  unsigned synced = 0, partial = 0;
  r.ops.invalidateHook = [&](const void *p, uint64_t n) {
    const auto *base = r.b.mem.data();
    if (p == base + layout.payload && n == layout.arena - layout.payload) return;
    if (p != base || n != layout.payload) { ++partial; return; }
    CHECK(r.b.aupFifo.empty());
    ++synced;
    CHECK(synced == r.b.framesWritten && synced == r.ops.liveFrames + 1);
    if (synced == 2) CHECK(optics.pending && !optics.focus.moveCount);
  };
  r.b.frameHook = [&](unsigned frame, bool before) {
    if (frame == 2 && before) {
      assert(optics.request({2, 720, 0}));
      r.b.rearSlave.noLens = loseLens; // Fail both the requested move and shutdown parking.
    }
  };
  const auto &result = stream.run(Sensor::rear, r.loader, r.pmic, r.so, survey);
  CHECK(!partial && synced == (loseLens ? 2u : 3u));
  if (loseLens) {
    assert(!result.ok && !result.cleanOff && result.bufferFreed);
    assert(result.failure == StreamFailure::table && r.ops.liveFrames == 1);
    assert(optics.focus.i2cErrors == 1 && !optics.focus.enabled && !optics.pending && !pmicRegs[14]);
    verify(r.b);
    return;
  }
  assert(result.ok && result.cleanOff && result.bufferFreed && r.ops.liveFrames == 3);
  assert(optics.length == raw.size() && !memcmp(optics.bytes, raw.data(), raw.size()));
  assert(optics.focus.moveCount == 1 && optics.focus.curDac == 720 && !pmicRegs[14]);
  verify(r.b);
}

// An opt-in client can see a valid AF block even if the EEPROM header page
// was read as zero. A zero-filled CRC field alone must not authenticate it.
static void malformedSession() {
  Connection c{kSm8750CameraRear};
  auto &o = c.optics;
  o.length = kY700RearCalBytes;
  synthetic(o.bytes, true);
  o.focus.version = 2;
  o.focus.supported = o.focus.enabled = 1;
  o.focus.maxDac = 1023;
  o.focus.curDac = o.focus.targetDac = 512;
  EldenCapture client{};
  client.requested = 1;
  assert(eldenBegin(&client, &c, c.sensor));
  const auto prior = client.cal;
  memset(o.bytes, 0, 0x27);
  EldenCapture blank{};
  blank.requested = 1;
  CHECK(!eldenBegin(&blank, &c, c.sensor));
  CHECK(blank.af.infDac == 320 && blank.af.macroDac == 704);
  auto front = Connection{kSm8750CameraFront};
  front.optics.length = kY700FrontCalBytes;
  synthetic(front.optics.bytes, false);
  front.optics.bytes[0] = 0; // bad module flag but valid outer checksum
  front.optics.bytes[0xe7f] = erhaiCalSumMod255(front.optics.bytes, 0xe7f);
  ErhaiCameraCalibration rejected{};
  CHECK(!erhaiCalParseFront(front.optics.bytes, front.optics.length, &rejected) && !rejected.valid);
  o.length = 0;
  auto reused = prior;
  eldenReadCalibration(&c, c.sensor, &reused);
  CHECK(!reused.valid && !reused.af.valid && !reused.lsc.valid);

  Sm8750CameraLiveFrame f{};
  f.sensor = c.sensor;
  f.width = f.height = 64;
  uint16_t image[64 * 64]{};
  for (unsigned i = 0; i < 180; ++i) {
    eldenFocus(&client, &c, &f, image, 1);
    if (o.pending) {
      o.focus.curDac = o.focus.targetDac;
      ++o.focus.moveCount;
      o.pending = false;
    }
  }
  CHECK(!c.moves && client.af.phase == kErhaiAfIdle);
  for (unsigned i = 0; i < 64 * 64; ++i) image[i] = i & 4 ? 740 : 200;
  eldenFocus(&client, &c, &f, image, 1);
  CHECK(o.pending && client.af.phase == kErhaiAfCoarseSweep);
  o.focus.targetDac = 4096; // malformed acknowledgement must not wedge future commands
  eldenFocus(&client, &c, &f, image, 1);
  CHECK(!client.pending && !client.focusing);

  // Cover the lens halfway through a sweep and uncover it after the cooldown.
  client.focusing = 1;
  client.af.phase = kErhaiAfLocked;
  client.af.lockedLuma = 0;
  client.af.lockedScore = 0;
  client.af.cooldownRemain = client.af.settleRemain = 0;
  o.pending = false;
  o.focus.targetDac = o.focus.curDac;
  eldenFocus(&client, &c, &f, image, 1);
  CHECK(o.pending && client.af.phase == kErhaiAfCoarseSweep);

  struct Cancelled {
    unsigned chunks = 0;
    bool liveCancelled() { return chunks != 0; }
    bool hasLens() { return true; }
    bool readCalibration(unsigned off, uint8_t *dst, unsigned n) {
      assert(off == 0 && n == 64);
      memset(dst, 0x5a, n);
      ++chunks;
      return true;
    }
  } cancelled;
  o.length = kY700RearCalBytes;
  o.prepare(cancelled, cancelled, false);
  CHECK(cancelled.chunks == 1 && !o.length && !o.focus.enabled && !o.pending);
  CHECK(!o.request({2, 200, 0}));
  cancelled.chunks = 0;
  o.prepare(cancelled, cancelled, true);
  CHECK(cancelled.chunks == 1 && !o.length && !o.focus.enabled);
  for (uint8_t b : o.bytes) CHECK(b == 0);
}

int main() {
  colors(kSm8750CameraGRBG);
  colors(kSm8750CameraRGGB);
  focusPeaks();
  focusRotation();
  malformedSession();
  if (failures) return 1;
  liveStream();
  liveStream(true);
  scenario(false);
  scenario(true);
  scenario(true, true);
  scenario(true, false, true);
  assert(!failures);
  puts("PASS ABI 2, read-only EEPROM bus, calibrated BGRA/420v, queued GT9764 CDAF, re-lock and failure paths");
}
