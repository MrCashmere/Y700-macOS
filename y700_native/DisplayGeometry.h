// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#pragma once
#include "frame.h"

// Quartz global coordinates in logical points. In a mirror set the
// drawable source supplies the desktop, the built-in panel its rotation.
typedef struct {
    double left,top,width,height,mainHeight;
    int angle,mirrored;
} Y7Layout;

static inline int y7layoutValid(Y7Layout d) {
    return d.angle>=0 && d.angle<=270 && d.angle%90==0 &&
           d.width>=1 && d.width<=65536 && d.height>=1 && d.height<=65536 &&
           d.mainHeight>=1 && d.mainHeight<=65536 &&
           d.left>=-1048576 && d.left<=1048576 && d.top>=-1048576 && d.top<=1048576;
}

// The keyboard rectangle uses a fixed grid for all aspect ratios. Keep its
// axes in the currently shown orientation. The kernel turns the finger.
static inline uint64_t y7desktopFrame(Y7Layout d,const char *frame) {
    double x,y,w,h;
    if(!y7layoutValid(d) || !y7parse(frame,&x,&y,&w,&h) ||
       !(w>=24 && h>=16 && w<=65536 && h<=65536))return Y7_TAG;
    // AppKit's global origin is at the lower left of the main display.
    double left=x-d.left, top=d.mainHeight-y-h-d.top;
    double right=left+w, bottom=top+h;
    if(!(left<d.width && top<d.height && right>0 && bottom>0))return Y7_TAG;
    if(left<0)left=0;
    if(top<0)top=0;
    if(right>d.width)right=d.width;
    if(bottom>d.height)bottom=d.height;
    Y7Rect r={(unsigned)(left*Y7_W/d.width+.5),(unsigned)(top*Y7_H/d.height+.5),
              (unsigned)(right*Y7_W/d.width+.5),(unsigned)(bottom*Y7_H/d.height+.5)};
    // A stale full-screen frame would consume every multi-finger gesture.
    if(!y7valid(r) || (!r.left && !r.top && r.right==Y7_W && r.bottom==Y7_H))return Y7_TAG;
    return y7pack(r);
}

static inline uint64_t y7viewport(Y7Layout d) {
    if(!d.mirrored || !y7layoutValid(d))return Y7_VIEW_CLEAR;
    // Aspect-fit in oriented physical pixels. A 16:9 landscape image has
    // 97-pixel insets which cannot be represented in the keyboard grid.
    unsigned w=d.angle%180?Y7_PANEL_H:Y7_PANEL_W;
    unsigned h=d.angle%180?Y7_PANEL_W:Y7_PANEL_H;
    double across=d.width*h, down=d.height*w;
    unsigned x=0,y=0;
    if(across<down)x=(unsigned)((down-across)*(w*.5)/down+.5);
    if(down<across)y=(unsigned)((across-down)*(h*.5)/across+.5);
    Y7Rect r={x,y,w-x,h-y};
    if((!x && !y) || r.right-r.left<w/4 || r.bottom-r.top<h/4)return Y7_VIEW_CLEAR;
    return (Y7_VIEW_CLEAR | ((uint64_t)(d.angle/90)<<48)) | (y7pack(r)-Y7_TAG);
}
