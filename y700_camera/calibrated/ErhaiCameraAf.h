// SPDX-License-Identifier: BSD-2-Clause-Patent
// Clean-room integer Contrast-Detection Autofocus (CDAF) controller for
// Lenovo Legion Y700 Gen 4 (TB322FC / elden) rear S5KJNS + GT9764 VCM.
//
// Zero heap allocations, pure integer arithmetic, safe for C11 and Objective-C.
// State machine:
//   COARSE_SWEEP -> FINE_CLIMB (+ 3-point parabolic refinement) -> LOCKED
//   LOCKED monitors sharpness and ROI luma with multi-frame hysteresis & cooldown
//   before re-triggering a new sweep on scene change.
#pragma once

#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
  kErhaiAfIdle = 0,
  kErhaiAfCoarseSweep = 1,
  kErhaiAfFineClimb = 2,
  kErhaiAfLocked = 3,
  kErhaiAfManual = 4,
} ErhaiAfPhase;

#define ERHAI_AF_DAC_MAX            1023u
#define ERHAI_AF_DEFAULT_INF_DAC    120u
#define ERHAI_AF_DEFAULT_MACRO_DAC  760u
#define ERHAI_AF_DEFAULT_SETTLE     2u   /* skip 2 frames (~66 ms @ 30 fps) after each VCM move */
#define ERHAI_AF_COOLDOWN_FRAMES    15u  /* 0.5 s lock hold before re-trigger eligible */
#define ERHAI_AF_RETRIG_STREAK      5u   /* consecutive out-of-focus frames to re-trigger */
#define ERHAI_AF_FINE_STEPS_MAX     16u

typedef struct {
  ErhaiAfPhase phase;
  uint16_t infDac;
  uint16_t macroDac;
  uint16_t curDac;
  uint16_t bestDac;
  uint16_t sweepStart;
  uint16_t sweepEnd;
  uint16_t sweepStep;
  uint8_t settleFrames;
  uint8_t settleRemain;
  uint8_t fineStep;
  uint8_t retrigStreak;
  uint8_t cooldownRemain;
  uint8_t fineCount;
  uint64_t bestScore;
  uint64_t lockedScore;
  uint64_t lastScore;
  uint32_t lockedLuma;
  uint32_t lastLuma;
  uint32_t lockCount;
  /* 3-point neighborhood around fine peak for parabolic interpolation */
  uint16_t fineDacs[ERHAI_AF_FINE_STEPS_MAX];
  uint64_t fineScores[ERHAI_AF_FINE_STEPS_MAX];
} ErhaiAfController;

static inline uint16_t erhaiAfClampDac(int32_t v, uint16_t lo, uint16_t hi)
{
  if (v < (int32_t)lo) return lo;
  if (v > (int32_t)hi) return hi;
  return (uint16_t)v;
}

static inline uint32_t erhaiAfAbsDiffU32(uint32_t a, uint32_t b)
{
  return a >= b ? (a - b) : (b - a);
}

static inline void erhaiAfInit(ErhaiAfController *af, uint16_t infDac, uint16_t macroDac, uint8_t settleFrames)
{
  if (!af) return;
  memset(af, 0, sizeof(*af));
  if (infDac > ERHAI_AF_DAC_MAX) infDac = ERHAI_AF_DEFAULT_INF_DAC;
  if (macroDac > ERHAI_AF_DAC_MAX) macroDac = ERHAI_AF_DEFAULT_MACRO_DAC;
  if (macroDac <= infDac + 32u) {
    infDac = ERHAI_AF_DEFAULT_INF_DAC;
    macroDac = ERHAI_AF_DEFAULT_MACRO_DAC;
  }
  af->infDac = infDac;
  af->macroDac = macroDac;
  af->curDac = (uint16_t)(((uint32_t)infDac + (uint32_t)macroDac) / 2u);
  af->bestDac = af->curDac;
  af->settleFrames = settleFrames;
  af->phase = kErhaiAfIdle;
}

static inline uint16_t erhaiAfTrigger(ErhaiAfController *af)
{
  if (!af) return 0u;
  const uint32_t span = (uint32_t)(af->macroDac - af->infDac);
  uint32_t step = span / 10u;
  if (step < 32u) step = 32u;
  if (step > 96u) step = 96u;
  af->phase = kErhaiAfCoarseSweep;
  af->sweepStart = af->infDac;
  af->sweepEnd = af->macroDac;
  af->sweepStep = (uint16_t)step;
  af->curDac = af->sweepStart;
  af->bestDac = af->sweepStart;
  af->bestScore = 0ULL;
  af->retrigStreak = 0u;
  af->cooldownRemain = 0u;
  af->fineCount = 0u;
  af->settleRemain = af->settleFrames;
  return af->curDac;
}

static inline uint16_t erhaiAfSetManual(ErhaiAfController *af, uint32_t dac)
{
  if (!af) return 0u;
  if (dac > ERHAI_AF_DAC_MAX) dac = ERHAI_AF_DAC_MAX;
  af->phase = kErhaiAfManual;
  af->curDac = (uint16_t)dac;
  af->bestDac = (uint16_t)dac;
  af->settleRemain = af->settleFrames;
  af->retrigStreak = 0u;
  return af->curDac;
}

static inline uint16_t erhaiAfFinalizeFinePeak(const ErhaiAfController *af)
{
  if (!af || af->fineCount == 0u) return af ? af->bestDac : 0u;
  uint8_t bestIdx = 0u;
  for (uint8_t i = 1u; i < af->fineCount; ++i) {
    if (af->fineScores[i] > af->fineScores[bestIdx]) bestIdx = i;
  }
  uint16_t peakDac = af->fineDacs[bestIdx];
  /* Parabolic sub-step refinement when interior peak has equidistant left/right brackets. */
  if (bestIdx > 0u && (uint8_t)(bestIdx + 1u) < af->fineCount) {
    uint64_t uL = af->fineScores[bestIdx - 1u];
    uint64_t uC = af->fineScores[bestIdx];
    uint64_t uR = af->fineScores[bestIdx + 1u];
    while ((uL | uC | uR) >= (1ULL << 48)) {
      uL >>= 4;
      uC >>= 4;
      uR >>= 4;
    }
    const int64_t sL = (int64_t)uL;
    const int64_t sC = (int64_t)uC;
    const int64_t sR = (int64_t)uR;
    const int64_t denom = sL - 2LL * sC + sR;
    if (denom < 0LL) {
      const int64_t step = (int64_t)af->fineStep;
      int64_t offset = ((sL - sR) * step) / (2LL * denom);
      const int64_t limit = step / 2LL;
      if (offset > limit) offset = limit;
      if (offset < -limit) offset = -limit;
      peakDac = erhaiAfClampDac((int32_t)peakDac + (int32_t)offset, af->infDac, af->macroDac);
    }
  }
  return peakDac;
}

/*
 * Feed one frame's sharpness score and mean ROI luma into the CDAF controller.
 * Returns 1 when a new VCM DAC command should be issued (written to *outNextDac),
 * or 0 when the lens should hold its current position.
 */
static inline int erhaiAfUpdate(ErhaiAfController *af, uint64_t score, uint32_t meanLuma, uint16_t *outNextDac)
{
  if (!af) return 0;
  af->lastScore = score;
  af->lastLuma = meanLuma;

  if (af->phase == kErhaiAfManual) return 0;

  if (af->phase == kErhaiAfIdle) {
    const uint16_t startDac = erhaiAfTrigger(af);
    if (outNextDac) *outNextDac = startDac;
    return 1;
  }

  /* Wait for lens mechanical settle & pipeline latency after the most recent move. */
  if (af->settleRemain > 0u) {
    --af->settleRemain;
    return 0;
  }

  if (af->phase == kErhaiAfCoarseSweep) {
    if (score >= af->bestScore) {
      af->bestScore = score;
      af->bestDac = af->curDac;
    }
    if ((uint32_t)af->curDac + (uint32_t)af->sweepStep <= (uint32_t)af->sweepEnd) {
      af->curDac = (uint16_t)(af->curDac + af->sweepStep);
      af->settleRemain = af->settleFrames;
      if (outNextDac) *outNextDac = af->curDac;
      return 1;
    }

    /* Transition to fine hill-climb scan across [best - coarseStep .. best + coarseStep]. */
    const int32_t half = (int32_t)af->sweepStep;
    const uint16_t fStart = erhaiAfClampDac((int32_t)af->bestDac - half, af->infDac, af->macroDac);
    const uint16_t fEnd = erhaiAfClampDac((int32_t)af->bestDac + half, af->infDac, af->macroDac);
    uint32_t fStep = (uint32_t)af->sweepStep / 4u;
    if (fStep < 8u) fStep = 8u;
    while (fStep < 64u && (uint32_t)(fEnd - fStart) / fStep + 1u > ERHAI_AF_FINE_STEPS_MAX) {
      fStep += 4u;
    }
    af->phase = kErhaiAfFineClimb;
    af->sweepStart = fStart;
    af->sweepEnd = fEnd;
    af->fineStep = (uint8_t)fStep;
    af->sweepStep = (uint16_t)fStep;
    af->curDac = fStart;
    af->bestDac = fStart;
    af->bestScore = 0ULL;
    af->fineCount = 0u;
    af->settleRemain = af->settleFrames;
    if (outNextDac) *outNextDac = af->curDac;
    return 1;
  }

  if (af->phase == kErhaiAfFineClimb) {
    if (af->fineCount < ERHAI_AF_FINE_STEPS_MAX) {
      af->fineDacs[af->fineCount] = af->curDac;
      af->fineScores[af->fineCount] = score;
      ++af->fineCount;
    }
    if (score >= af->bestScore) {
      af->bestScore = score;
      af->bestDac = af->curDac;
    }
    if (af->fineCount < ERHAI_AF_FINE_STEPS_MAX &&
        (uint32_t)af->curDac + (uint32_t)af->sweepStep <= (uint32_t)af->sweepEnd) {
      af->curDac = (uint16_t)(af->curDac + af->sweepStep);
      af->settleRemain = af->settleFrames;
      if (outNextDac) *outNextDac = af->curDac;
      return 1;
    }

    const uint16_t lockedDac = erhaiAfFinalizeFinePeak(af);
    af->phase = kErhaiAfLocked;
    af->curDac = lockedDac;
    af->bestDac = lockedDac;
    af->lockedScore = af->bestScore;
    af->lockedLuma = meanLuma;
    af->retrigStreak = 0u;
    af->cooldownRemain = ERHAI_AF_COOLDOWN_FRAMES;
    af->settleRemain = af->settleFrames;
    ++af->lockCount;
    if (outNextDac) *outNextDac = lockedDac;
    return 1;
  }

  /* kErhaiAfLocked: refresh baseline on first settled frame if lockedScore was low, then watch for scene change. */
  if (af->cooldownRemain > 0u) {
    --af->cooldownRemain;
    if (score > af->lockedScore) af->lockedScore = score;
    if (af->lockedLuma == 0u) af->lockedLuma = meanLuma;
    return 0;
  }

  const int scoreDrop = (af->lockedScore > 64ULL) && (score * 100ULL < af->lockedScore * 75ULL);
  const int scoreJump = (af->lockedScore > 64ULL) && (score * 100ULL > af->lockedScore * 145ULL);
  const int lumaShift = (af->lockedLuma > 16u) &&
                        (erhaiAfAbsDiffU32(meanLuma, af->lockedLuma) * 100u > af->lockedLuma * 22u);

  if (scoreDrop || scoreJump || lumaShift) {
    ++af->retrigStreak;
    if (af->retrigStreak >= ERHAI_AF_RETRIG_STREAK) {
      const uint16_t startDac = erhaiAfTrigger(af);
      if (outNextDac) *outNextDac = startDac;
      return 1;
    }
  } else {
    af->retrigStreak = 0u;
  }
  return 0;
}

#ifdef __cplusplus
}
#endif
