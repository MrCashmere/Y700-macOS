// SPDX-License-Identifier: MIT
#pragma once
#include "Panel.h"
static inline int y7parse(const char *frame,double *x,double *y,double *w,double *h) {
    int end=-1;
    return frame && sscanf(frame," {{ %lf , %lf } , { %lf , %lf }} %n",x,y,w,h,&end)==4 &&
           end>=0 && !frame[end];
}
static inline uint64_t y7frame(const char *frame) {
    double x,y,w,h;
    if(!y7parse(frame,&x,&y,&w,&h))return Y7_TAG;
    // Check positive bounds before any FP to unsigned cast, also rejecting NaN/Inf.
    if(!(x>=0 && y>=0 && w>=24 && h>=16 && x+w<=Y7_W && y+h<=Y7_H))return Y7_TAG;
    Y7Rect r={(unsigned)(x+.5),(unsigned)(Y7_H-y-h+.5),(unsigned)(x+w+.5),(unsigned)(Y7_H-y+.5)};
    return y7valid(r)?y7pack(r):Y7_TAG;
}
