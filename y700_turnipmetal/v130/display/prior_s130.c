// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Non-counted original S130 analyzer ambiguity regression; entirely synthetic.
#include <stdint.h>
#include <stdio.h>
#include "FrameTraceAnalyze.h"
#define ms(x) ((uint64_t)(x)*1000000ULL)
int main(void) {
  const ErhaiTraceEntry g[]={{ms(1),1,42,11,0},{ms(2),1,42,12,1},
    {ms(3),2,41,40,0},{ms(4),2,42,41,1},{ms(6),2,42,41,0}};
  const ErhaiTraceEntry d[]={{ms(0),16,17,0,0},{ms(2),17,17,0,91},
    {ms(5),18,91,42,7},{ms(10),21,91,3,0}};
  ErhaiTraceSummary s;
  int rc=erhaiTraceAnalyzeEntries(g,5,0,d,4,0,1,1,120,&s);
  if(rc) return rc;
  printf("gpu samples=%zu mean_ms=%.1f\n",s.gpu_render_ms.n,s.gpu_render_ms.mean);
  return s.gpu_render_ms.n!=1;
}
