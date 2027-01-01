// SPDX-License-Identifier: MIT
// Shared panel geometry: screen and window bounds are in AppKit points.
#pragma once

typedef struct { double x,y; } Point;
typedef struct { double width,height; } Size;
typedef struct { Point origin; Size size; } Rect;
static inline Rect rect(double x,double y,double w,double h){return (Rect){{x,y},{w,h}};}
extern double floor(double);
static inline double keyboardClamp(double x,double lo,double hi){return x<lo?lo:x>hi?hi:x;}

static inline int keyboardScreenUsable(Rect v) {
    return __builtin_isfinite(v.origin.x) && __builtin_isfinite(v.origin.y) &&
           __builtin_isfinite(v.size.width) && __builtin_isfinite(v.size.height) &&
           __builtin_isfinite(v.origin.x+v.size.width) &&
           __builtin_isfinite(v.origin.y+v.size.height) &&
           v.size.width>0 && v.size.height>0;
}

// Preserve the original sizing on ordinary displays; budget for both axes
// on short or restricted work areas. 480 points keeps the five-row keyboard
// above its minimum usable canvas size. Leave the caller's frame untouched
// if the work area cannot accommodate even that minimum.
static inline int keyboardPanelFrame(Rect v,int small,Rect *out) {
    if(!out || !keyboardScreenUsable(v))return 0;
    double maxW=floor(v.size.width-8), maxH=floor(v.size.height-12);
    if(maxW<480 || maxH<198)return 0;
    double w=floor(keyboardClamp(v.size.width*(small?.66:.90),640,small?850:1260));
    if(w>maxW)w=maxW;
    // A generous upper bound, then correct for rounding before returning.
    double verticalLimit=floor((maxH-60)/.288);
    if(verticalLimit<480)verticalLimit=480;
    if(w>verticalLimit)w=verticalLimit;
    double h=floor(w*.288)+60;
    if(w<480 || h>maxH)return 0;
    *out=rect(v.origin.x+floor((v.size.width-w)/2),v.origin.y+6,w,h);
    return 1;
}

// A display can change while the user holds the drag bar. Do not clamp
// against an inverted interval; the caller must lay out the panel again.
static inline int keyboardDragOrigin(Rect v,Rect b,Point requested,Point *out) {
    if(!out || !keyboardScreenUsable(v) ||
       !__builtin_isfinite(requested.x) || !__builtin_isfinite(requested.y) ||
       !__builtin_isfinite(b.size.width) || !__builtin_isfinite(b.size.height) ||
       b.size.width<=0 || b.size.height<=0 ||
       b.size.width>v.size.width || b.size.height>v.size.height)return 0;
    *out=(Point){keyboardClamp(requested.x,v.origin.x,v.origin.x+v.size.width-b.size.width),
                 keyboardClamp(requested.y,v.origin.y,v.origin.y+v.size.height-b.size.height)};
    return 1;
}
