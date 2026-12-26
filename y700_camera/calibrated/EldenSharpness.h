// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stddef.h>
#include <stdint.h>

// ----------------------------------------------------------------------------- Userland CDAF Focus Sharpness Metric

// Pure scalar reference for stride-2 same-Bayer-phase squared gradient energy (Tenengrad-style)
// with noise coring threshold (suppresses high-ISO shot noise without altering flat/edge monotonicity).
static inline uint64_t erhaiIspFocusScoreLinearScalar(const uint16_t *lin, uint32_t srcW, uint32_t srcH,
                                                      uint32_t roiX, uint32_t roiY, uint32_t roiW, uint32_t roiH,
                                                      uint32_t noiseThresh, uint32_t *outMeanLuma)
{
  if (outMeanLuma) *outMeanLuma = 0u;
  if (!lin || srcW < 8u || srcH < 8u || roiW < 4u || roiH < 4u) return 0ULL;
  uint32_t x0 = roiX < 2u ? 2u : roiX;
  uint32_t y0 = roiY < 2u ? 2u : roiY;
  uint32_t x1 = (roiX + roiW > srcW - 2u) ? (srcW - 2u) : (roiX + roiW);
  uint32_t y1 = (roiY + roiH > srcH - 2u) ? (srcH - 2u) : (roiY + roiH);
  if (x1 <= x0 || y1 <= y0) return 0ULL;

  const uint16_t th = (uint16_t)(noiseThresh > 1023u ? 1023u : noiseThresh);
  uint64_t energy = 0ULL;
  uint64_t lumaSum = 0ULL;
  uint64_t count = 0ULL;

  for (uint32_t y = y0; y < y1; y += 2u) {
    const uint16_t *r0 = lin + (size_t)y * srcW;
    const uint16_t *rM2 = r0 - (size_t)2u * srcW;
    const uint16_t *rP2 = r0 + (size_t)2u * srcW;
    for (uint32_t x = x0; x < x1; ++x) {
      const uint16_t c = r0[x];
      const uint16_t aL = r0[x - 2u], aR = r0[x + 2u];
      const uint16_t aU = rM2[x], aD = rP2[x];
      uint32_t gx = aR >= aL ? (uint32_t)(aR - aL) : (uint32_t)(aL - aR);
      uint32_t gy = aD >= aU ? (uint32_t)(aD - aU) : (uint32_t)(aU - aD);
      gx = gx > th ? (gx - th) : 0u;
      gy = gy > th ? (gy - th) : 0u;
      energy += (uint64_t)gx * gx + (uint64_t)gy * gy;
      lumaSum += c;
      ++count;
    }
  }
  if (count == 0ULL) return 0ULL;
  if (outMeanLuma) *outMeanLuma = (uint32_t)(lumaSum / count);
  return (energy * 256ULL) / count;
}

// Convenience wrapper: centered 30% x 30% ROI with noise coring threshold 6 (10-bit linear counts).
static inline uint64_t erhaiIspFocusScoreCenter(const uint16_t *lin, uint32_t srcW, uint32_t srcH,
                                                int rotate180, uint32_t *outMeanLuma)
{
  if (!lin || srcW < 8u || srcH < 8u) {
    if (outMeanLuma) *outMeanLuma = 0u;
    return 0ULL;
  }
  const uint32_t roiW = ((srcW * 3u) / 10u) & ~1u;
  const uint32_t roiH = ((srcH * 3u) / 10u) & ~1u;
  const uint32_t roiX = ((srcW - roiW) / 2u) & ~1u;
  const uint32_t roiY = ((srcH - roiH) / 2u) & ~1u;
  // Rear AF historically saw the 180-degree image. In the other view
  // preserve those exact sensor pixels. X is dense, Y ends at y+h-2.
  return erhaiIspFocusScoreLinearScalar(lin, srcW, srcH, rotate180 ? roiX : srcW - roiX - roiW,
                                        rotate180 ? roiY : srcH - roiY - roiH + 1u, roiW, roiH, 6u, outMeanLuma);
}
