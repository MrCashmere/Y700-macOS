// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include <string.h>
#include "Sm8750CameraABI.h"

namespace sm8750camera {
// One instance owned by the live stream. The existing serving lock serializes
// commands and replies. Only the capture thread ever touches the I2C bus.
struct EldenOptics {
  uint8_t bytes[kY700FrontCalBytes];
  unsigned length;
  Sm8750CameraFocusInfo focus;
  bool pending;

  // Called after sensor ID and mode setup, before publishing the first frame.
  // Read only the calibration prefix on the active sensor's own bus. There is
  // no additional rail vote, address scan, retry, or power cycle.
  template<class Session, class Ops> void prepare(Session &s, Ops &ops, bool rear) {
    // Before first publication no reader can hold a calibration lease.
    memset(this, 0, sizeof *this);
    focus.version = kSm8750CameraLiveVersion;
    if (rear && s.hasLens()) {
      focus.supported = focus.enabled = 1;
      focus.targetDac = focus.curDac = 512; // GT9764 03/04 initialization
      focus.maxDac = kSm8750CameraFocusDacMax;
    }
    const unsigned size = rear ? kY700RearCalBytes : kY700FrontCalBytes;
    for (unsigned off = 0; off < size; off += 64) {
      const unsigned n = size - off < 64 ? size - off : 64;
      if (ops.liveCancelled()) {
        memset(this, 0, sizeof *this);
        return;
      }
      if (!s.readCalibration(off, bytes + off, n)) {
        memset(bytes, 0, sizeof bytes);
        return;
      }
    }
    length = size;
  }

  bool snapshot(unsigned sensor, const Sm8750CameraEepromReadArgs &req,
                Sm8750CameraEepromReadReply &out) const {
    if (req.version != kSm8750CameraLiveVersion || req.sensor != sensor ||
        req.flags != kY700EepromLive || !req.length || req.length > sizeof out.data ||
        req.offset >= length || req.length > length - req.offset) return false;
    memset(&out, 0, sizeof out);
    out.version = req.version;
    out.sensor = sensor;
    out.i2cAddr = kY700EepromAddr;
    out.totalBytes = length;
    out.offset = req.offset;
    out.length = req.length;
    // The sensor is still powered. Only LiveStop's cleanOff reports shutdown.
    out.endEnable = kY700RailsActive;
    memcpy(out.data, bytes + req.offset, req.length);
    return true;
  }

  bool request(const Sm8750CameraFocusSetArgs &req) {
    if (req.version != kSm8750CameraLiveVersion || req.flags || !focus.enabled ||
        req.dac > focus.maxDac || pending) return false;
    pending = true;
    focus.targetDac = req.dac;
    return true;
  }

  template<class Session, class Ops> bool move(Session &s, Ops &ops) {
    ops.lockOptics();
    const bool wanted = pending;
    const unsigned to = focus.targetDac;
    ops.unlockOptics();
    if (!wanted || ops.liveCancelled()) return true;
    const bool ok = s.focus(to);
    ops.lockOptics();
    if (ok) {
      focus.curDac = to;
      ++focus.moveCount;
    } else {
      ++focus.i2cErrors;
      focus.enabled = 0;
    }
    pending = false;
    ops.unlockOptics();
    return ok;
  }
};
}
