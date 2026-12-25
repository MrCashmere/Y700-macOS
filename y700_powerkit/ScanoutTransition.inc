// SPDX-License-Identifier: BSD-2-Clause-Patent
// Adapted from drivers/soc/display/dpu/SleepScanout.h for a dual link panel.
inline bool readable(const IntfSample &s)
{
  // A frame counter may legitimately roll through UINT32_MAX.
  for (int i = 0; i < 2; ++i)
    if (s.te[i] == ~0u || s.st[i] == ~0u || s.cen[i] == ~0u) return false;
  return true;
}

inline uint32_t linkMask(const uint32_t (&reg)[2]) { return (reg[0] & 1u) | ((reg[1] & 1u) << 1); }

struct State {
  uint32_t stoppedMask = 0;
  bool stopped = false;
  unsigned seq = 0;
  uint32_t counted = 0;
};
struct Outcome {
  bool ok = false;
  uint32_t wroteMask = 0;
  IntfSample before{}, after{};
  const char *why = "ok";
  bool unsafe = false;
};

template <class Rd, class DelayUs>
inline bool confirm(Rd rd, DelayUs delayUs, uint32_t active, uint32_t counted, Outcome &out)
{
  // Check the write, the hardware status and progress separately. Never use
  // a newly disabled counter to waive the pre-sleep progress requirement.
  IntfSample a{};
  auto sample = [&](IntfSample &s) {
    s = sampleIntf(rd);
    if (readable(s)) return true;
    out.unsafe = true;
    out.why = "bus-reads-ones";
    return false;
  };
  auto settled = [&](const IntfSample &s) {
    return linkMask(s.te) == active && linkMask(s.st) == active && (linkMask(s.cen) & counted) == counted;
  };
  for (uint32_t ms = 0; ms < kPollMaxMs; ++ms) {
    delayUs(1000u);
    if (!sample(a)) return false;
    if (settled(a)) break;
  }
  if (active) out.before = a;
  if (!settled(a)) { out.after = a; return false; }
  delayUs(kConfirmWindowUs);
  if (!sample(out.after) || !settled(out.after)) return false;
  for (int i = 0; i < 2; ++i) {
    if (!(a.cen[i] & 1u)) continue;
    if (!(out.after.cen[i] & 1u)) return false;
    const uint32_t delta = out.after.f[i] - a.f[i];
#ifdef Y700_TM03
    // A counter reset or stale read can look like a moving link. Use
    // unsigned distance so a real UINT32_MAX -> 0 rollover still counts.
    if ((active & (1u << i)) && delta >= 0x80000000u) {
      out.why = "scanout-counter-regressed";
      return false;
    }
#endif
    if (bool(delta) != bool(active & (1u << i))) return false;
  }
  return true;
}

template <class Rd, class Wr, class DelayUs>
inline Outcome stop(Rd rd, Wr wr, DelayUs delayUs, bool gateOpen, const char *gateWhy, State &st)
{
  Outcome out;
  if (st.stopped) { out.why = "already-stopped"; return out; }
  st = State{0, false, st.seq + 1, 0};
  if (!gateOpen) { out.why = gateWhy ? gateWhy : "clock-gate"; return out; }
  const IntfSample a = sampleIntf(rd);
  out.before = a;
  if (!readable(a)) { out.unsafe = true; out.why = "bus-reads-ones"; return out; }
  const uint32_t mask = linkMask(a.te);
  const uint32_t counted = linkMask(a.cen) & mask;
  for (int i = 0; i < 2; ++i)
    if (mask & (1u << i)) wr(kIntfStride * uint32_t(i) + kIntfTe, 0u);
  out.wroteMask = mask;
  if (!confirm(rd, delayUs, 0, counted, out)) {
    if (out.unsafe) return out;  // No more writes after losing register access.
    out.why = "still-running";
    if (!mask) { out.unsafe = true; return out; }
    for (int i = 0; i < 2; ++i)
      if (mask & (1u << i)) wr(kIntfStride * uint32_t(i) + kIntfTe, a.te[i]);
    if (!confirm(rd, delayUs, mask, counted, out)) {
      if (!out.unsafe) out.why = "undo-unconfirmed";
      out.unsafe = true;
    }
    return out;
  }
  st.stoppedMask = mask; st.stopped = true; st.counted = counted;
  out.ok = true;
  out.why = mask ? "stopped" : "already-stopped";
  return out;
}

template <class Rd, class Wr, class DelayUs>
inline Outcome start(Rd rd, Wr wr, DelayUs delayUs, State &st)
{
  Outcome out;
  const uint32_t mask = st.stoppedMask, counted = st.counted;
#ifdef Y700_TM03
  // A real sleep with two idle links still needs readable, stationary
  // scanout on resume. A duplicate wake has no entry to validate.
  if (st.stopped && !mask) {
    st = State{0, false, st.seq, 0};
    out.why = "idle-scanout-unconfirmed";
    out.ok = confirm(rd, delayUs, 0, counted, out);
    if (out.ok) out.why = "nothing-to-start";
    else out.unsafe = true;
    return out;
  }
#endif
  st = State{0, false, st.seq, 0};
  if (!mask) { out.ok = true; out.why = "nothing-to-start"; return out; }
  if (!readable(sampleIntf(rd))) { out.unsafe = true; out.why = "bus-reads-ones"; return out; }
  for (int i = 0; i < 2; ++i)
    if (mask & (1u << i)) wr(kIntfStride * uint32_t(i) + kIntfTe, 1u);
  out.wroteMask = mask;
  out.why = "not-running";
  out.ok = confirm(rd, delayUs, mask, counted, out);
  if (out.ok) out.why = "running";
  else out.unsafe = true;
  return out;
}
