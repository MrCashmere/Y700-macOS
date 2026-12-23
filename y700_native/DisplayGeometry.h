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
    if(!y7keyboard(r))return Y7_TAG;
    return y7pack(r);
}

// On a single rotated internal screen, a floating keyboard may occupy
// only a small part of its owning window. Never route that whole window.
static inline int y7smallPanel(Y7Layout d,uint64_t saved) {
    Y7Rect a=y7unpack(saved);
    return y7layoutValid(d) && !d.mirrored && d.angle!=0 &&
           (saved>>48)==(Y7_TAG>>48) && y7keyboard(a) &&
           2*(a.right-a.left)*(a.bottom-a.top)<Y7_W*Y7_H;
}

// An online but inactive secondary display still rules out single-panel
// fallback. Recheck rotation in case the topology changed during this tick.
static inline int y7singlePanel(Y7Layout d,uint64_t saved,int builtin,int active,
                                int mirror,int onlineOK,unsigned online,int shown) {
    return builtin && active && !mirror && onlineOK && online==1 &&
           d.left==0 && d.top==0 && d.mainHeight==d.height &&
           shown==d.angle && y7smallPanel(d,saved);
}

static inline int y7windowAlpha(int present,double alpha,int single) {
    return present ? alpha>0 && alpha<=1 : !!single;
}

// An out-of-range preference must not count as an explicit override of
// native input at 0 degrees. Mode 8 disables keyboard pointer conversion.
static inline int y7keyboardMode(Y7Layout d,int valid,long mode,int desktopAxes) {
    if(!y7layoutValid(d))return 8;
    if(valid && mode>=0 && mode<=8)return (int)mode;
    if(d.mirrored)return 0;
    if(d.angle==0)return 8;
    return desktopAxes?1:0;
}
static inline int y7pointerMode(Y7Layout d,int valid,long mode) {
    return y7keyboardMode(d,valid,mode,0);
}

// Compare the saved AppKit rectangle to an actual visible keyboard window.
// Quartz supplies the window's top left in global desktop points. Never
// convert touches in the part of a stale frame extending outside that window.
static inline uint64_t y7visiblePanelOnScreen(Y7Layout d,uint64_t saved,
                                      double x,double y,double w,double h,int singleInternal) {
    const Y7Rect a=y7unpack(saved);
    if(!y7layoutValid(d) || (saved>>48)!=(Y7_TAG>>48) || !y7keyboard(a) ||
       !(w>=24 && w<=65536 && h>=16 && h<=65536))return Y7_TAG;
    double l=(x-d.left)*Y7_W/d.width,t=(y-d.top)*Y7_H/d.height;
    double r=l+w*Y7_W/d.width,b=t+h*Y7_H/d.height;
    if(!(l<a.right && r>a.left && t<a.bottom && b>a.top))return Y7_TAG;
    if(singleInternal && y7smallPanel(d,saved) &&
       l<=a.left && t<=a.top && r>=a.right && b>=a.bottom)return saved;
    if(l<a.left)l=a.left;
    if(r>a.right)r=a.right;
    if(t<a.top)t=a.top;
    if(b>a.bottom)b=a.bottom;
    Y7Rect clipped={(unsigned)(l+.5),(unsigned)(t+.5),(unsigned)(r+.5),(unsigned)(b+.5)};
    if(!y7keyboard(clipped))return Y7_TAG;
    unsigned overlap=(clipped.right-clipped.left)*(clipped.bottom-clipped.top);
    if(2*overlap<(a.right-a.left)*(a.bottom-a.top) ||
       2*overlap<w*Y7_W/d.width*h*Y7_H/d.height)return Y7_TAG;
    return y7pack(clipped);
}

static inline uint64_t y7visiblePanel(Y7Layout d,uint64_t saved,
                                      double x,double y,double w,double h) {
    return y7visiblePanelOnScreen(d,saved,x,y,w,h,0);
}

// Use a desktop-oriented HID report when the panel mirrors an unrotated
// external source. The single-display and panel-led paths keep native axes.
static inline int y7mirrorAxes(Y7Layout d,int requested,int externalSource,int sourceAngle) {
    if(!y7layoutValid(d) || d.mirrored!=1 || !d.angle)return 0;
    if(requested>=0 && requested<=2)return requested;
    return externalSource && sourceAngle==0 ? 1:0;
}

// Low two tag bits hold the internal panel's quarter turns. The next two
// request no additional rotation, forward rotation or inverse rotation of
// direct contacts. Unsupported settings revert together to automatic fit.
static inline uint64_t y7calibratedView(Y7Layout d,int axes,int crop) {
    if(d.mirrored!=1 || !y7layoutValid(d))return Y7_VIEW_CLEAR;
    if(axes<0 || axes>2 || crop<0 || crop>1)axes=crop=0;
    // Aspect-fit in oriented physical pixels. A 16:9 landscape image has
    // 97-pixel insets which cannot be represented in the keyboard grid.
    unsigned w=d.angle%180?Y7_PANEL_H:Y7_PANEL_W;
    unsigned h=d.angle%180?Y7_PANEL_W:Y7_PANEL_H;
    unsigned x=0,y=0;
    if(!crop) {
        double across=d.width*h, down=d.height*w;
        if(across<down)x=(unsigned)((down-across)*(w*.5)/down+.5);
        if(down<across)y=(unsigned)((across-down)*(h*.5)/across+.5);
    }
    Y7Rect r={x,y,w-x,h-y};
    if((!axes && !x && !y) || r.right-r.left<w/4 || r.bottom-r.top<h/4)return Y7_VIEW_CLEAR;
    uint64_t mode=(uint64_t)(axes*4+d.angle/90);
    return Y7_VIEW_CLEAR | (mode<<48) | (y7pack(r)-Y7_TAG);
}

static inline uint64_t y7viewport(Y7Layout d) {
    return y7calibratedView(d,0,0);
}
