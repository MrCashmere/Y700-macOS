// SPDX-License-Identifier: BSD-2-Clause-Patent
// Clean-room runtime EEPROM calibration parser and ISO-adaptive 17x13 LSC gain grid builder
// for Lenovo Legion Y700 Gen 4 (TB322FC / elden) Rear S5KJNS and Front GC08A8 cameras.
//
// Zero unit-specific calibration data or serial numbers are embedded in code: every tablet
// parses and CRC/checksum-verifies its own live read-only EEPROM snapshot at runtime.
#pragma once

#include "Sm8750CameraABI.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
  ERHAI_CAL_LSC_W = 17u,
  ERHAI_CAL_LSC_H = 13u,
  ERHAI_CAL_LSC_N = ERHAI_CAL_LSC_W * ERHAI_CAL_LSC_H,

  /* Minimum EEPROM byte prefix required for full runtime AF + AWB + LSC calibration. */
  ERHAI_CAL_REAR_MIN_BYTES = 0x07e1u,   /* Covers 0x0000..0x07e0 (1 x 2048 B chunk) */
  ERHAI_CAL_FRONT_MIN_BYTES = 0x0e80u,  /* Covers 0x0000..0x0e7f (2 x 2048 B chunks) */
  ERHAI_CAL_REAR_READ_BYTES = 2048u,
  ERHAI_CAL_FRONT_READ_BYTES = 4096u,

  /* Q8 fixed-point constants (256 == 1.0x). */
  ERHAI_CAL_LSC_UNITY_Q8 = 256u,
  ERHAI_CAL_LSC_RAW_GAIN_MAX_Q8 = 1280u,    /* 5.0x sanity ceiling for stored optical gain */
  ERHAI_CAL_LSC_OUT_GAIN_MAX_Q8 = 896u,     /* 3.5x ceiling for per-channel render gain */
  ERHAI_CAL_LSC_LOW_ISO_ALPHA_Q8 = 218u,    /* 0.85 luma vignette recovery at low ISO */
  ERHAI_CAL_LSC_HIGH_ISO_ALPHA_Q8 = 141u,   /* 0.55 luma vignette recovery at high ISO */
  ERHAI_CAL_LSC_LOW_ISO_LUMA_CAP_Q8 = 717u, /* 2.80x max luma corner lift at low ISO */
  ERHAI_CAL_LSC_HIGH_ISO_LUMA_CAP_Q8 = 512u /* 2.00x max luma corner lift at high ISO */
};

typedef struct {
  uint8_t valid;
  uint16_t infDac;
  uint16_t macroDac;
  uint16_t searchInfDac;
  uint16_t searchMacroDac;
  uint16_t infDistMm;
  uint16_t macroDistMm;
} ErhaiCalAf;

typedef struct {
  uint8_t valid;
  float unitRg;
  float unitBg;
  float unitGbGr;
  float goldenRg;
  float goldenBg;
  float goldenGbGr;
  float trimR; /* goldenRg / unitRg */
  float trimB; /* goldenBg / unitBg */
} ErhaiCalAwb;

typedef struct {
  uint8_t valid;
  uint16_t cx[4]; /* R, Gr, Gb, B */
  uint16_t cy[4];
} ErhaiCalOptCenter;

typedef struct {
  uint8_t valid;
  uint16_t raw[4][ERHAI_CAL_LSC_N];    /* Verified 10-bit transmission [R, Gr, Gb, B] */
  uint16_t gainQ8[3][ERHAI_CAL_LSC_N]; /* Full optical Q8 gain [R, G=(Gr+Gb)/2, B] */
} ErhaiCalLsc;

typedef struct {
  uint32_t sensor;
  uint8_t valid;
  uint8_t headerOk;
  ErhaiCalAf af;
  ErhaiCalAwb awb;
  ErhaiCalOptCenter optCenter;
  ErhaiCalLsc lsc;
} ErhaiCameraCalibration;

typedef struct {
  uint16_t r[ERHAI_CAL_LSC_N];
  uint16_t g[ERHAI_CAL_LSC_N];
  uint16_t b[ERHAI_CAL_LSC_N];
} ErhaiIspLscGrid;

static inline uint16_t erhaiCalReadBe16(const uint8_t *p)
{
  return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static inline uint16_t erhaiCalClampU16(uint32_t v, uint32_t lo, uint32_t hi)
{
  if (v < lo) return (uint16_t)lo;
  if (v > hi) return (uint16_t)hi;
  return (uint16_t)v;
}

/* Standard CRC-16/BUYPASS: poly=0x8005, init=0x0000, refin=false, refout=false, xorout=0x0000. */
static inline uint16_t erhaiCalCrc16Buypass(const uint8_t *buf, size_t len)
{
  uint16_t crc = 0x0000u;
  if (!buf) return 0u;
  for (size_t i = 0; i < len; ++i) {
    crc ^= (uint16_t)((uint16_t)buf[i] << 8);
    for (unsigned bit = 0; bit < 8u; ++bit) {
      if (crc & 0x8000u) crc = (uint16_t)((crc << 1) ^ 0x8005u);
      else crc = (uint16_t)(crc << 1);
    }
  }
  return crc;
}

/* 1-byte module checksum: (sum(bytes) % 255) + 1. */
static inline uint8_t erhaiCalSumMod255(const uint8_t *buf, size_t len)
{
  uint32_t sum = 0u;
  if (!buf) return 0u;
  for (size_t i = 0; i < len; ++i) sum += buf[i];
  return (uint8_t)((sum % 255u) + 1u);
}

static inline int erhaiCalFinalizeLsc(ErhaiCalLsc *lsc)
{
  if (!lsc) return 0;
  uint32_t peak[4] = {0u, 0u, 0u, 0u};
  for (unsigned ch = 0u; ch < 4u; ++ch) {
    for (unsigned k = 0u; k < ERHAI_CAL_LSC_N; ++k) {
      const uint16_t v = lsc->raw[ch][k];
      if (v < 128u || v > 1023u) return 0;
      if (v > peak[ch]) peak[ch] = v;
    }
    /* Center grid node (col=8, row=6 -> index 110) must be near optical peak. */
    if (peak[ch] < 900u || lsc->raw[ch][6u * ERHAI_CAL_LSC_W + 8u] < 850u) return 0;
  }

  const uint32_t peakG2 = peak[1] + peak[2];
  for (unsigned k = 0u; k < ERHAI_CAL_LSC_N; ++k) {
    const uint32_t r = lsc->raw[0][k];
    const uint32_t g2 = (uint32_t)lsc->raw[1][k] + (uint32_t)lsc->raw[2][k];
    const uint32_t b = lsc->raw[3][k];
    const uint32_t grQ8 = (peak[0] * ERHAI_CAL_LSC_UNITY_Q8 + (r >> 1)) / r;
    const uint32_t ggQ8 = (peakG2 * ERHAI_CAL_LSC_UNITY_Q8 + (g2 >> 1)) / g2;
    const uint32_t gbQ8 = (peak[3] * ERHAI_CAL_LSC_UNITY_Q8 + (b >> 1)) / b;
    lsc->gainQ8[0][k] = erhaiCalClampU16(grQ8, ERHAI_CAL_LSC_UNITY_Q8, ERHAI_CAL_LSC_RAW_GAIN_MAX_Q8);
    lsc->gainQ8[1][k] = erhaiCalClampU16(ggQ8, ERHAI_CAL_LSC_UNITY_Q8, ERHAI_CAL_LSC_RAW_GAIN_MAX_Q8);
    lsc->gainQ8[2][k] = erhaiCalClampU16(gbQ8, ERHAI_CAL_LSC_UNITY_Q8, ERHAI_CAL_LSC_RAW_GAIN_MAX_Q8);
  }
  lsc->valid = 1u;
  return 1;
}

/* Parse TB322FC Rear QTech S5KJNS EEPROM (CRC-16/BUYPASS per block). */
static inline int erhaiCalParseRear(const uint8_t *buf, size_t len, ErhaiCameraCalibration *out)
{
  if (!out) return 0;
  memset(out, 0, sizeof(*out));
  out->sensor = kSm8750CameraRear;
  if (!buf || len < ERHAI_CAL_REAR_MIN_BYTES) return 0;

  /* 1) Module header [0x0000..0x0024], BE CRC @ 0x0025..0x0026 (barcode bytes never retained). */
  // BUYPASS starts at zero, so a blank header with a zero CRC also matches.
  uint8_t present = 0;
  for (unsigned i = 0; i < 0x25u; ++i) present |= buf[i];
  if (!present || erhaiCalCrc16Buypass(buf, 0x25u) != erhaiCalReadBe16(buf + 0x25u)) return 0;
  out->headerOk = 1u;

  /* 2) AF block [0x0027..0x003e], BE CRC @ 0x003f..0x0040. */
  if (erhaiCalCrc16Buypass(buf + 0x0027u, 0x0018u) == erhaiCalReadBe16(buf + 0x003fu)) {
    const uint16_t d0 = erhaiCalReadBe16(buf + 0x0027u);
    const uint16_t c0 = erhaiCalReadBe16(buf + 0x0029u);
    const uint16_t d1 = erhaiCalReadBe16(buf + 0x002bu);
    const uint16_t c1 = erhaiCalReadBe16(buf + 0x002du);
    uint16_t macroDist = 0u, infDist = 0u, rawMacro = 0u, rawInf = 0u;
    if (d0 < d1) {
      macroDist = d0; rawMacro = c0;
      infDist = d1;   rawInf = c1;
    } else if (d1 < d0) {
      macroDist = d1; rawMacro = c1;
      infDist = d0;   rawInf = c0;
    }
    if (macroDist >= 50u && macroDist <= 500u && infDist >= 1000u && infDist <= 60000u &&
        (rawMacro & 0x3fu) == 0u && (rawInf & 0x3fu) == 0u) {
      const uint16_t infDac = (uint16_t)(rawInf >> 6);
      const uint16_t macroDac = (uint16_t)(rawMacro >> 6);
      if (infDac < macroDac && (uint32_t)(macroDac - infDac) >= 64u && macroDac <= 1023u) {
        const uint32_t span = (uint32_t)(macroDac - infDac);
        uint32_t margin = span / 5u;
        if (margin < 32u) margin = 32u;
        if (margin > 80u) margin = 80u;
        out->af.valid = 1u;
        out->af.infDac = infDac;
        out->af.macroDac = macroDac;
        out->af.searchInfDac = (uint16_t)(infDac > margin ? (infDac - margin) : 0u);
        out->af.searchMacroDac = (uint16_t)((uint32_t)macroDac + margin <= 1023u ? ((uint32_t)macroDac + margin) : 1023u);
        out->af.infDistMm = infDist;
        out->af.macroDistMm = macroDist;
      }
    }
  }

  /* 3) AWB block [0x0041..0x006b], BE CRC @ 0x006c..0x006d (Q14 Golden @ 0x53, Unit @ 0x61). */
  if (erhaiCalCrc16Buypass(buf + 0x0041u, 0x002bu) == erhaiCalReadBe16(buf + 0x006cu)) {
    const uint16_t gRg = erhaiCalReadBe16(buf + 0x0053u);
    const uint16_t gBg = erhaiCalReadBe16(buf + 0x0055u);
    const uint16_t gGbGr = erhaiCalReadBe16(buf + 0x0057u);
    const uint16_t uRg = erhaiCalReadBe16(buf + 0x0061u);
    const uint16_t uBg = erhaiCalReadBe16(buf + 0x0063u);
    const uint16_t uGbGr = erhaiCalReadBe16(buf + 0x0065u);
    if (gRg >= 4096u && gRg <= 28672u && gBg >= 4096u && gBg <= 28672u &&
        uRg >= 4096u && uRg <= 28672u && uBg >= 4096u && uBg <= 28672u &&
        gGbGr >= 12288u && gGbGr <= 20480u && uGbGr >= 12288u && uGbGr <= 20480u) {
      const float trimR = (float)gRg / (float)uRg;
      const float trimB = (float)gBg / (float)uBg;
      if (trimR >= 0.75f && trimR <= 1.33f && trimB >= 0.75f && trimB <= 1.33f) {
        out->awb.valid = 1u;
        out->awb.goldenRg = (float)gRg / 16384.0f;
        out->awb.goldenBg = (float)gBg / 16384.0f;
        out->awb.goldenGbGr = (float)gGbGr / 16384.0f;
        out->awb.unitRg = (float)uRg / 16384.0f;
        out->awb.unitBg = (float)uBg / 16384.0f;
        out->awb.unitGbGr = (float)uGbGr / 16384.0f;
        out->awb.trimR = trimR;
        out->awb.trimB = trimB;
      }
    }
  }

  /* 4) Optical Center block [0x006e..0x007d], BE CRC @ 0x007e..0x007f. */
  if (erhaiCalCrc16Buypass(buf + 0x006eu, 0x0010u) == erhaiCalReadBe16(buf + 0x007eu)) {
    int ok = 1;
    for (unsigned ch = 0u; ch < 4u; ++ch) {
      const uint16_t cx = erhaiCalReadBe16(buf + 0x006eu + ch * 4u);
      const uint16_t cy = erhaiCalReadBe16(buf + 0x006eu + ch * 4u + 2u);
      if (cx < 1000u || cx > 3100u || cy < 700u || cy > 2400u) ok = 0;
      out->optCenter.cx[ch] = cx;
      out->optCenter.cy[ch] = cy;
    }
    if (ok) out->optCenter.valid = 1u;
  }

  /* 5) Planar 17x13x4 LSC block [0x00f7..0x07de], BE CRC @ 0x07df..0x07e0. */
  if (erhaiCalCrc16Buypass(buf + 0x00f7u, 1768u) == erhaiCalReadBe16(buf + 0x07dfu)) {
    for (unsigned ch = 0u; ch < 4u; ++ch) {
      const uint8_t *plane = buf + 0x00f7u + (size_t)ch * (ERHAI_CAL_LSC_N * 2u);
      for (unsigned k = 0u; k < ERHAI_CAL_LSC_N; ++k) {
        out->lsc.raw[ch][k] = erhaiCalReadBe16(plane + (size_t)k * 2u);
      }
    }
    (void)erhaiCalFinalizeLsc(&out->lsc);
  }

  out->valid = (out->af.valid || out->awb.valid || out->lsc.valid) ? 1u : 0u;
  return out->valid ? 1 : 0;
}

/* Parse TB322FC Front Sunwin GC08A8 EEPROM ((sum % 255) + 1 per block + whole-EEPROM checksum). */
static inline int erhaiCalParseFront(const uint8_t *buf, size_t len, ErhaiCameraCalibration *out)
{
  if (!out) return 0;
  memset(out, 0, sizeof(*out));
  out->sensor = kSm8750CameraFront;
  if (!buf || len < ERHAI_CAL_FRONT_MIN_BYTES) return 0;

  /* Whole-EEPROM checksum at 0x0e7f must match before trusting any block. */
  if (erhaiCalSumMod255(buf, 0x0e7fu) != buf[0x0e7fu]) return 0;

  /* 1) Module header: flag @ 0x0000, data [0x0001..0x001d], cksum @ 0x001e. */
  if (buf[0] != 1u || erhaiCalSumMod255(buf + 1u, 0x1du) != buf[0x1eu]) return 0;
  out->headerOk = 1u;

  /* 2) AWB: flag @ 0x001f, data [0x0020..0x003b], cksum @ 0x003c (Q10 Unit @ 0x20, Golden @ 0x26). */
  if (buf[0x001fu] == 0x01u && erhaiCalSumMod255(buf + 0x0020u, 0x001cu) == buf[0x003cu]) {
    const uint16_t uRg = erhaiCalReadBe16(buf + 0x0020u);
    const uint16_t uBg = erhaiCalReadBe16(buf + 0x0022u);
    const uint16_t uGbGr = erhaiCalReadBe16(buf + 0x0024u);
    const uint16_t gRg = erhaiCalReadBe16(buf + 0x0026u);
    const uint16_t gBg = erhaiCalReadBe16(buf + 0x0028u);
    const uint16_t gGbGr = erhaiCalReadBe16(buf + 0x002au);
    if (uRg >= 256u && uRg <= 1792u && uBg >= 256u && uBg <= 1792u &&
        gRg >= 256u && gRg <= 1792u && gBg >= 256u && gBg <= 1792u &&
        uGbGr >= 768u && uGbGr <= 1280u && gGbGr >= 768u && gGbGr <= 1280u) {
      const float trimR = (float)gRg / (float)uRg;
      const float trimB = (float)gBg / (float)uBg;
      if (trimR >= 0.75f && trimR <= 1.33f && trimB >= 0.75f && trimB <= 1.33f) {
        out->awb.valid = 1u;
        out->awb.unitRg = (float)uRg / 1024.0f;
        out->awb.unitBg = (float)uBg / 1024.0f;
        out->awb.unitGbGr = (float)uGbGr / 1024.0f;
        out->awb.goldenRg = (float)gRg / 1024.0f;
        out->awb.goldenBg = (float)gBg / 1024.0f;
        out->awb.goldenGbGr = (float)gGbGr / 1024.0f;
        out->awb.trimR = trimR;
        out->awb.trimB = trimB;
      }
    }
  }

  /* 3) Interleaved 17x13x4 [R, Gr, Gb, B] LSC: flag @ 0x0795, data [0x0796..0x0e7d], cksum @ 0x0e7e. */
  if (buf[0x0795u] == 0x01u && erhaiCalSumMod255(buf + 0x0796u, 1768u) == buf[0x0e7eu]) {
    for (unsigned k = 0u; k < ERHAI_CAL_LSC_N; ++k) {
      const uint8_t *pt = buf + 0x0796u + (size_t)k * 8u;
      out->lsc.raw[0][k] = erhaiCalReadBe16(pt + 0u);
      out->lsc.raw[1][k] = erhaiCalReadBe16(pt + 2u);
      out->lsc.raw[2][k] = erhaiCalReadBe16(pt + 4u);
      out->lsc.raw[3][k] = erhaiCalReadBe16(pt + 6u);
    }
    (void)erhaiCalFinalizeLsc(&out->lsc);
  }

  out->valid = (out->awb.valid || out->lsc.valid) ? 1u : 0u;
  return out->valid ? 1 : 0;
}

static inline int erhaiCalParseForSensor(uint32_t sensor, const uint8_t *buf, size_t len,
                                         ErhaiCameraCalibration *out)
{
  if (sensor == kSm8750CameraRear) return erhaiCalParseRear(buf, len, out);
  if (sensor == kSm8750CameraFront) return erhaiCalParseFront(buf, len, out);
  if (out) memset(out, 0, sizeof(*out));
  return 0;
}

/*
 * Build a render-ready, orientation-matched, ISO-adaptive Q8 LSC gain mesh.
 * - Preserves 100% of relative R/G and B/G chroma shading correction at every ISO.
 * - Tempers luma corner boost smoothly as noiseLevel rises [0..256] so low-light corners stay clean.
 * - Flips (col, row) by 180 degrees once when rotate180 != 0 to match unpacked lin[] orientation.
 */
static inline int erhaiCalBuildLscGrid(const ErhaiCalLsc *lsc, int rotate180, uint32_t noiseLevel,
                                       ErhaiIspLscGrid *out)
{
  if (!lsc || !lsc->valid || !out) return 0;
  if (noiseLevel > 256u) noiseLevel = 256u;

  const uint32_t alphaSpan = ERHAI_CAL_LSC_LOW_ISO_ALPHA_Q8 - ERHAI_CAL_LSC_HIGH_ISO_ALPHA_Q8;
  const uint32_t capSpan = ERHAI_CAL_LSC_LOW_ISO_LUMA_CAP_Q8 - ERHAI_CAL_LSC_HIGH_ISO_LUMA_CAP_Q8;
  const uint32_t alphaQ8 = ERHAI_CAL_LSC_LOW_ISO_ALPHA_Q8 - ((alphaSpan * noiseLevel + 128u) >> 8);
  const uint32_t lumaCapQ8 = ERHAI_CAL_LSC_LOW_ISO_LUMA_CAP_Q8 - ((capSpan * noiseLevel + 128u) >> 8);

  for (unsigned row = 0u; row < ERHAI_CAL_LSC_H; ++row) {
    const unsigned srcRow = rotate180 ? (ERHAI_CAL_LSC_H - 1u - row) : row;
    for (unsigned col = 0u; col < ERHAI_CAL_LSC_W; ++col) {
      const unsigned srcCol = rotate180 ? (ERHAI_CAL_LSC_W - 1u - col) : col;
      const unsigned dstIdx = row * ERHAI_CAL_LSC_W + col;
      const unsigned srcIdx = srcRow * ERHAI_CAL_LSC_W + srcCol;

      const uint32_t gFullR = lsc->gainQ8[0][srcIdx];
      const uint32_t gFullG = lsc->gainQ8[1][srcIdx];
      const uint32_t gFullB = lsc->gainQ8[2][srcIdx];
      const uint32_t denomG = gFullG >= ERHAI_CAL_LSC_UNITY_Q8 ? gFullG : ERHAI_CAL_LSC_UNITY_Q8;

      const uint32_t deltaG = denomG - ERHAI_CAL_LSC_UNITY_Q8;
      uint32_t gLuma = ERHAI_CAL_LSC_UNITY_Q8 + ((deltaG * alphaQ8 + 128u) >> 8);
      if (gLuma > lumaCapQ8) gLuma = lumaCapQ8;

      const uint32_t gR = (gLuma * gFullR + (denomG >> 1)) / denomG;
      const uint32_t gB = (gLuma * gFullB + (denomG >> 1)) / denomG;

      out->r[dstIdx] = erhaiCalClampU16(gR, ERHAI_CAL_LSC_UNITY_Q8, ERHAI_CAL_LSC_OUT_GAIN_MAX_Q8);
      out->g[dstIdx] = erhaiCalClampU16(gLuma, ERHAI_CAL_LSC_UNITY_Q8, ERHAI_CAL_LSC_OUT_GAIN_MAX_Q8);
      out->b[dstIdx] = erhaiCalClampU16(gB, ERHAI_CAL_LSC_UNITY_Q8, ERHAI_CAL_LSC_OUT_GAIN_MAX_Q8);
    }
  }
  return 1;
}

static inline void erhaiIspLscCoord(uint32_t pos, uint32_t dim, uint32_t cells,
                                    uint8_t *outIdx, uint16_t *outFracQ8)
{
  if (dim <= 1u || cells == 0u) {
    *outIdx = 0u;
    *outFracQ8 = 0u;
    return;
  }
  if (pos >= dim - 1u) {
    *outIdx = (uint8_t)(cells - 1u);
    *outFracQ8 = 256u;
    return;
  }
  const uint32_t maxQ8 = cells << 8;
  uint32_t q8 = (uint32_t)(((uint64_t)pos * maxQ8 + ((dim - 1u) >> 1)) / (dim - 1u));
  if (q8 >= maxQ8) {
    *outIdx = (uint8_t)(cells - 1u);
    *outFracQ8 = 256u;
    return;
  }
  *outIdx = (uint8_t)(q8 >> 8);
  *outFracQ8 = (uint16_t)(q8 & 255u);
}

static inline void erhaiIspLscInterpRow(const ErhaiIspLscGrid *grid, uint32_t sy, uint32_t srcH,
                                        uint16_t rowR[ERHAI_CAL_LSC_W],
                                        uint16_t rowG[ERHAI_CAL_LSC_W],
                                        uint16_t rowB[ERHAI_CAL_LSC_W])
{
  uint8_t iy = 0u;
  uint16_t fy = 0u;
  erhaiIspLscCoord(sy, srcH, ERHAI_CAL_LSC_H - 1u, &iy, &fy);
  const uint32_t wy0 = 256u - (uint32_t)fy;
  const uint32_t wy1 = (uint32_t)fy;
  const unsigned base0 = (unsigned)iy * ERHAI_CAL_LSC_W;
  const unsigned base1 = base0 + ERHAI_CAL_LSC_W;
  for (unsigned c = 0u; c < ERHAI_CAL_LSC_W; ++c) {
    rowR[c] = (uint16_t)(((uint32_t)grid->r[base0 + c] * wy0 + (uint32_t)grid->r[base1 + c] * wy1 + 128u) >> 8);
    rowG[c] = (uint16_t)(((uint32_t)grid->g[base0 + c] * wy0 + (uint32_t)grid->g[base1 + c] * wy1 + 128u) >> 8);
    rowB[c] = (uint16_t)(((uint32_t)grid->b[base0 + c] * wy0 + (uint32_t)grid->b[base1 + c] * wy1 + 128u) >> 8);
  }
}

static inline uint32_t erhaiIspLscInterpCol(const uint16_t row[ERHAI_CAL_LSC_W], uint8_t ix, uint16_t fx)
{
  const uint32_t wx0 = 256u - (uint32_t)fx;
  const uint32_t wx1 = (uint32_t)fx;
  return (((uint32_t)row[ix] * wx0 + (uint32_t)row[ix + 1u] * wx1 + 128u) >> 8);
}

static inline void erhaiIspLscSamplePoint(const ErhaiIspLscGrid *grid, uint32_t sx, uint32_t sy,
                                          uint32_t srcW, uint32_t srcH,
                                          uint32_t *outR, uint32_t *outG, uint32_t *outB)
{
  uint8_t ix = 0u, iy = 0u;
  uint16_t fx = 0u, fy = 0u;
  erhaiIspLscCoord(sx, srcW, ERHAI_CAL_LSC_W - 1u, &ix, &fx);
  erhaiIspLscCoord(sy, srcH, ERHAI_CAL_LSC_H - 1u, &iy, &fy);
  const uint32_t wx0 = 256u - (uint32_t)fx, wx1 = (uint32_t)fx;
  const uint32_t wy0 = 256u - (uint32_t)fy, wy1 = (uint32_t)fy;
  const unsigned i00 = (unsigned)iy * ERHAI_CAL_LSC_W + ix;
  const unsigned i01 = i00 + 1u;
  const unsigned i10 = i00 + ERHAI_CAL_LSC_W;
  const unsigned i11 = i10 + 1u;

  const uint32_t r0 = ((uint32_t)grid->r[i00] * wx0 + (uint32_t)grid->r[i01] * wx1 + 128u) >> 8;
  const uint32_t r1 = ((uint32_t)grid->r[i10] * wx0 + (uint32_t)grid->r[i11] * wx1 + 128u) >> 8;
  const uint32_t g0 = ((uint32_t)grid->g[i00] * wx0 + (uint32_t)grid->g[i01] * wx1 + 128u) >> 8;
  const uint32_t g1 = ((uint32_t)grid->g[i10] * wx0 + (uint32_t)grid->g[i11] * wx1 + 128u) >> 8;
  const uint32_t b0 = ((uint32_t)grid->b[i00] * wx0 + (uint32_t)grid->b[i01] * wx1 + 128u) >> 8;
  const uint32_t b1 = ((uint32_t)grid->b[i10] * wx0 + (uint32_t)grid->b[i11] * wx1 + 128u) >> 8;

  *outR = (r0 * wy0 + r1 * wy1 + 128u) >> 8;
  *outG = (g0 * wy0 + g1 * wy1 + 128u) >> 8;
  *outB = (b0 * wy0 + b1 * wy1 + 128u) >> 8;
}

#ifdef __cplusplus
}
#endif
