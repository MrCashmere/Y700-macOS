// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Exercise the exact board strides and both userland conversion paths.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "CameraPreview.h"
#include "ErhaiCameraIsp.h"
#include "Sm8750CameraABI.h"
static void check(unsigned w, unsigned h, unsigned stride, unsigned bayer, int rear)
{
    const size_t n = (size_t)w*h, bytes = (size_t)stride*h;
    const unsigned outw=1280, outh=720;
    assert(bytes <= kSm8750CameraSlotBytes);
    uint8_t *raw = malloc(bytes), *rgb = malloc(3*n/4), *preview = malloc(n);
    float *work = malloc(3*n/4*sizeof(float));
    uint16_t *lin = malloc(n*sizeof(uint16_t));
    uint8_t *yuv = malloc(outw*outh*3/2);
    assert(raw && rgb && preview && work && lin && yuv);
    memset(raw, 0xee, bytes);
    for (unsigned y=0; y<h; y++) {
        for (unsigned g=0; g<w/4; g++) {
            uint8_t *p = raw + (size_t)y*stride + 5*g;
            memset(p, y < h/2 ? 29 : 164, 4);
            p[4] = 0;
        }
    }
    Sm8750IspStats stats = {0};
    assert(!erhaiPreview(raw,w,h,stride,bayer,64,1,rear,work,rgb,preview,&stats));
    assert(stats.width == w/2 && stats.height == h/2);
    assert((preview[n/4] > preview[3*n/4]) == rear);
    assert(abs((int)preview[n/4] - preview[3*n/4]) > 20);
    ErhaiIspAwbState awb = {0};
    assert(!erhaiIspRender(raw,bytes,w,h,stride,bayer,64,rear,lin,n,&awb,1,
                           yuv,outw,yuv+outw*outh,outw,outw,outh));
    assert((yuv[outw*outh/4] > yuv[3*outw*outh/4]) == rear);
    assert(abs((int)yuv[outw*outh/4] - yuv[3*outw*outh/4]) > 20);
    free(yuv); free(lin); free(work); free(preview); free(rgb); free(raw);
}
int main(void)
{
    check(4080,3072,5100,kSm8750CameraGRBG,1);
    check(4080,3072,5104,kSm8750CameraGRBG,1);
    check(3264,2448,4080,kSm8750CameraRGGB,0);
    puts("PASS Y700 full-size RAW10 to preview and 720p 420v, stride and rotation");
}
