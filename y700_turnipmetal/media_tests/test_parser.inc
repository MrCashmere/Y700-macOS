// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Inject failures immediately before the next real dfrm. Reuse its token to catch leaked credits.
static void reject(Session &s, const Bytes &data, uint32_t token, const char *reason) {
  const auto order = s.hevcDecodeOrder, accepted = s.frames.accepted;
  const auto poc = s.hevcPoc;
  const auto phase = s.hevcAccess.phase();
  const bool submitted = s.nativeInputSubmitted;
  const auto msg = request({0, data, {}}, token, Reset::False);
  contract::InputReport r;
  assert(queue(&s, msg.data(), uint32_t(msg.size()), token, r, false, nullptr, 0) == kBadData);
  assert(r.token == token && !std::strcmp(r.decision, reason));
  assert(s.started && !s.firstError && !s.lock->held && !allocations && !s.frames.pending);
  assert(s.frames.accepted == accepted && s.frames.retired == accepted && !s.frames.find(token));
  assert(s.frames.inputsEmpty() && s.frames.loansEmpty());
  assert(s.nativeInputSubmitted == submitted && s.hevcDecodeOrder == order && s.hevcAccess.phase() == phase);
  assert(s.hevcPoc.initialized == poc.initialized && s.hevcPoc.prevMsb == poc.prevMsb && s.hevcPoc.prevLsb == poc.prevLsb);
}

static void malformed(Session &s, const Packet &p) {
  // Frame 4 is a single inter slice in these fixed-GOP clips.
  const auto &au = p.data;
  assert(au.size() > 12 && vtwire::be32(au.data()) == au.size() - 4);
  auto bad = [&](const Bytes &data) {
    reject(s, data, p.pts + 1, "sample-not-qualified");
    Bytes out(data.size(), 0xa5);
    assert(!codec::normalize(data.data(), uint32_t(data.size()), out.data(), uint32_t(out.size()), s.config, false));
    assert(out == Bytes(data.size(), 0xa5));
  };
  bad(Bytes(au.begin(), au.end() - 1));
  bad(s.config.isHevc() ? Bytes{0, 0, 0, 3, 78, 1, 0x80} : Bytes{0, 0, 0, 2, 9, 0xf0}); // No VCL.

  Bytes data = au;
  data[4] |= 0x80; // forbidden_zero_bit
  bad(data);
  data = au;
  data.insert(data.begin(), 4, 0); // Empty NAL before a valid one.
  bad(data);
  data = au;
  vtwire::put32(data.data() + data.size() - 4, 1); // Unescaped start code within the NAL.
  bad(data);
  if (s.config.isHevc()) {
    data = au;
    data[5] &= 0xf8; // nuh_temporal_id_plus1 must be nonzero.
    bad(data);
    data = au;
    data[6] &= 0x7f; // No first slice for this picture.
    bad(data);
  }
}

static void outOfOrder(Session &s, const std::vector<Packet> &stream, unsigned start, const Packet &next) {
  // Reorder intact RASLs from the two GOPs. The parser must distinguish a
  // forbidden leading picture from a legitimate, acknowledged null image.
  unsigned leading;
  if (!start && (next.pts == 0 || next.pts == 4)) leading = 6; // Before IRAP or after IDR.
  else if (start == 8 && s.hevcDecodeOrder == 1) leading = 14; // POC above CRA 8.
  else if (start == 8 && next.pts == 10) leading = 6; // After trailing picture 12.
  else return;
  const auto it = std::find_if(stream.begin(), stream.end(), [=](const Packet &p) { return p.pts == leading; });
  assert(it != stream.end() && (it->pic.nalType == 8 || it->pic.nalType == 9));
  reject(s, it->data, next.pts + 1, "hevc-random-access");
}
