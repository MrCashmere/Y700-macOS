// SPDX-License-Identifier: BSD-2-Clause-Patent
// TM03 additions to the staged Flipper. CTL and the two scanout windows
// must agree before the swap can release its previous surface.
  bool scalePending = false, flushObserved = false, bootDeferred = false;

  // A fault may arrive while CTL still owns an older command. If that
  // command used up the timeout, no revert was issued. Only a boot request
  // under the transaction lock may finish it. Never restart direct flips.
  void finishDeferredBoot() {
    if (!bootDeferred || state != State::failed || !smmuOn || !path.ok ||
        hw.rd(path.flushPa()) != 0) return;
    const auto ctl = path.ctlPa();
    const auto active = hw.rd(ctl + kCtlPipeActive);
    if ((active & ~cursor::kFetchBit[0]) != 0x30000u ||
        hw.rd(ctl + kCtlFetchActive) != active || hw.rd(ctl + kCtlLayerActive) != 3 ||
        hw.rd(ctl + kCtlIntfActive) != 6 || hw.rd(path.flushPa()) != 0) return;
    bootDeferred = false;
    programmedValid = cursorProgrammedValid = false;
    revert("previous panel transaction drained");
  }

  bool nativeGeometry(unsigned i) {
    const auto b = kMdp + kPipes[i].base;
    if (hw.rd(b + kOutSize) != scaling[i].value[0] || hw.rd(b + kOutXy) != scaling[i].value[1]) return false;
    for (unsigned j = 0; j < scale::kCount; ++j)
      if (scale::kRegs[j] != kOpMode && hw.rd(b + scale::kRegs[j]) != scaling[i].value[j]) return false;
    return true;
  }

  bool baseMatches(const Target &t, bool geometry) {
    if (!scaleReady) return true;
    const bool compressed = t.flagsStride != 0;
    const bool layout = geometry || compressed != bool(current.flagsStride) || t.surface != current.surface;
    if (layout && compressed)
      for (auto w : ubwc::kMdssWords)
        if (hw.rd(kMdss + w.offset) != w.value) return false;
    for (unsigned i = 0; i < 2; ++i) {
      const auto b = kMdp + kPipes[i].base;
      const auto &p = path.pipe[i];
      const auto &plain = plainRows[i];
      // Even same-size flips can change the pixel / metadata windows and pitch.
      if (hw.rd(b + kSrc0Addr) != t.base ||
          hw.rd(b + kYStride0) != ((p.ystride0 & 0xffff0000u) | t.stride) ||
          (compressed && hw.rd(b + kSrc2Addr) != t.flags)) return false;
      if (!layout) continue;
      const uint32_t format = p.format[0] & ~(t.surface && path.alpha ? kFormatAlphaEnable : 0u);
      const uint32_t op = plain.opMode | (isScaled(t) ? scale::kPixelExtension : 0u) |
                          (compressed ? ubwc::kOpModeDecompress : 0u);
      if (hw.rd(b + kOpMode) != op || (hw.rd(b + kMultirect) & 1u) ||
          hw.rd(b + kSrcFormat) != (compressed ? (format & ~ubwc::kFormatFrameMask) | ubwc::kFormatFrameUbwc : format) ||
          hw.rd(b + kYStride1) != (compressed ? t.flagsStride : plain.flagsStride) ||
          (!compressed && hw.rd(b + kSrc2Addr) != plain.flagsAddress)) return false;
      for (unsigned j = 0; j < ubwc::kPipeWordCount; ++j) {
        const auto w = ubwc::kPipeWords[j];
        if (hw.rd(b + w.offset) != (compressed ? w.value : plain.word[j])) return false;
      }
    }
    if (!geometry) return true;
    return isScaled(t)
      ? panelScale::matches([this](uint64_t pa){ return hw.rd(pa); }, t.sourceWidth, t.sourceHeight)
      : nativeGeometry(0) && nativeGeometry(1);
  }

  bool cursorMatches(const cursor::Target &t, uint32_t mask) {
    if (!scaleReady || !cursorReady) return true;
    const auto &c = t.half[0];
    const uint32_t active = 0x30000u | (c.active ? cursor::kFetchBit[0] : 0u);
    if (hw.rd(path.ctlPa() + kCtlFetchActive) != active || hw.rd(path.ctlPa() + kCtlPipeActive) != active) return false;
    if (!c.active) {
      for (unsigned i = 0; i < 2; ++i)
        if (hw.rd(kMdp + kLmBase + kLmStride * i + lmStage(cursor::kStage) + kLmFgSrcSel) != cursor::kNoSource) return false;
      return true;
    }
    // Replay just the changed DMA4 fields into a read-only comparator.
    // A clipped move can change the pixel extensions as well as OUT_XY.
    struct Compare {
      Hw &io;
      bool ok = true;
      uint32_t rd(uint64_t pa) { return io.rd(pa); }
      void wr(uint64_t pa, uint32_t expected) {
        if (pa != kMdp + kPipes[cursor::kPipeIndex[0]].base + kUbwcError && ok)
          ok = io.rd(pa) == expected;
      }
    } check{hw};
    auto previous = cursorCurrent;
    if (mask & cursor::kCtlFlushBit) previous.half[0].active = false;
    cursor::program(check, path.ctlPa(), previous, true, t, cursorDefaults);
    return check.ok;
  }

  bool confirmScale(uint32_t mask) {
    if ((mask & path.flushMask) && scaleReady &&
        (!programmedValid || !baseMatches(programmed, scalePending || unlatched))) {
      programmedValid = false;
      return false;
    }
    if ((mask & ~path.flushMask) && (!cursorProgrammedValid || !cursorMatches(cursorProgrammed, mask))) return false;
    if (mask & path.flushMask) scalePending = false;
    return true;
  }
