// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "ErhaiCameraAf.h"
#include "ErhaiCameraEepromCal.h"
#include "EldenSharpness.h"

// Shared by the CMIO extension, application and CLI. An older driver rejects
// the opt-in property and keeps its original one-shot scan.
typedef struct {
  ErhaiCameraCalibration cal;
  ErhaiAfController af;
  uint32_t moves;
  int requested, started, focusing, pending;
} EldenCapture;

static inline void eldenReadCalibration(io_connect_t conn, uint32_t sensor, ErhaiCameraCalibration *cal)
{
  memset(cal, 0, sizeof *cal);
  const uint32_t total = sensor == kSm8750CameraRear ? kY700RearCalBytes : kY700FrontCalBytes;
  uint8_t bytes[kY700FrontCalBytes];
  for (uint32_t off = 0; off < total;) {
    uint32_t n = total - off;
    if (n > kSm8750CameraEepromChunkMax) n = kSm8750CameraEepromChunkMax;
    Sm8750CameraEepromReadArgs req = {kSm8750CameraLiveVersion, sensor, off, n, kY700EepromLive};
    Sm8750CameraEepromReadReply reply;
    size_t size = sizeof reply;
    if (IOConnectCallStructMethod(conn, kSm8750CameraReadEeprom, &req, sizeof req, &reply, &size) ||
        size != sizeof reply || reply.version != req.version || reply.sensor != sensor ||
        reply.i2cAddr != kY700EepromAddr || reply.totalBytes != total || reply.offset != off ||
        reply.length != n || reply.endEnable != kY700RailsActive || reply.zeroLeak) return;
    memcpy(bytes + off, reply.data, n);
    off += n;
  }
  if (!erhaiCalParseForSensor(sensor, bytes, total, cal) || !cal->headerOk)
    memset(cal, 0, sizeof *cal);
}

static inline int eldenLens(io_connect_t conn, Sm8750CameraFocusInfo *info)
{
  size_t size = sizeof *info;
  return !IOConnectCallStructMethod(conn, kSm8750CameraLiveFocusInfo, NULL, 0, info, &size) &&
         size == sizeof *info && info->version == kSm8750CameraLiveVersion &&
         info->supported == 1 && info->enabled == 1 && !info->i2cErrors && info->minDac == 0 &&
         !info->reserved && info->curDac <= info->maxDac && info->targetDac <= info->maxDac &&
         info->maxDac == kSm8750CameraFocusDacMax;
}

// Read once after the first validated lease. State is discarded on reconnect.
static inline const ErhaiCameraCalibration *eldenBegin(EldenCapture *c, io_connect_t conn, uint32_t sensor)
{
  if (!c->requested || (sensor != kSm8750CameraRear && sensor != kSm8750CameraFront)) return NULL;
  if (!c->started) {
    c->started = 1;
    eldenReadCalibration(conn, sensor, &c->cal);
    Sm8750CameraFocusInfo info;
    if (sensor == kSm8750CameraRear && eldenLens(conn, &info)) {
      c->focusing = 1;
      c->moves = info.moveCount;
      // Stream::streamLive acknowledges a move before publishing its
      // pre-move exposure. All ring slots can still hold older frames.
      // Discard both the queued and in-flight frames before settling.
      erhaiAfInit(&c->af, c->cal.af.valid ? c->cal.af.searchInfDac : 320,
                  c->cal.af.valid ? c->cal.af.searchMacroDac : 704,
                  ERHAI_AF_DEFAULT_SETTLE + kSm8750CameraSlots + 1);
    }
  }
  return c->cal.valid && c->cal.sensor == sensor ? &c->cal : NULL;
}

static inline void eldenFocus(EldenCapture *c, io_connect_t conn, const Sm8750CameraLiveFrame *f,
                              const uint16_t *lin, int rotate180)
{
  if (!c->focusing || f->sensor != kSm8750CameraRear) return;
  if (c->pending) {
    Sm8750CameraFocusInfo info;
    if (!eldenLens(conn, &info) || info.targetDac != c->af.curDac ||
        (info.moveCount != c->moves && (info.curDac != c->af.curDac || info.moveCount != c->moves + 1u))) {
      c->focusing = c->pending = 0;
      return;
    }
    if (info.moveCount == c->moves) return;
    c->pending = 0;
    c->moves = info.moveCount;
  }
  uint16_t dac = 0;
  uint32_t luma = 0;
  const uint64_t score = erhaiIspFocusScoreCenter(lin, f->width, f->height, rotate180, &luma);
  // A blank preview has no peak. Starting a sweep here would lock at zero
  // sharpness with no luma or contrast baseline to detect an uncovered lens.
  if (!score && c->af.phase == kErhaiAfIdle) return;
  // If the scene went dark mid-sweep, the locked state cannot compare
  // against a zero reference. Restart as soon as a settled edge returns.
  if (score && c->af.phase == kErhaiAfLocked && !c->af.lockedScore && !c->af.settleRemain)
    c->af.phase = kErhaiAfIdle;
  if (!erhaiAfUpdate(&c->af, score, luma, &dac)) return;
  Sm8750CameraFocusSetArgs req = {kSm8750CameraLiveVersion, dac, 0};
  if (IOConnectCallStructMethod(conn, kSm8750CameraLiveSetFocus, &req, sizeof req, NULL, NULL))
    c->focusing = 0;
  else c->pending = 1;
}
