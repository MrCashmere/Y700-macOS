// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "Panel.h"

// The close button can terminate Assistive Control while leaving both
// virtualKeyboardOnOff and the last PanelFrame in CFPreferences.
static inline int panelRunning(int finished,int hidden,int terminated) {
    return finished && !hidden && !terminated;
}
static inline int repairLockPanel(int locked,int awake,int checked,int enabled,
                                  int switchControl,int present) {
    return locked && awake && checked && enabled && !switchControl && !present;
}
static inline uint64_t panelRequest(uint64_t frame,int running,int mode) {
    if(!running || frame==Y7_TAG || mode==8)return Y7_TAG;
    if(mode<0 || mode>7)mode=0;
    return (frame-Y7_TAG) | ((uint64_t)(0x5940+mode)<<48);
}
// Keep the existing landscape (270 degree) encoding intact. The two
// bits above the mode specify the additional clockwise quarter turns.
static inline uint64_t panelRequestForAngle(uint64_t frame,int running,int mode,int angle) {
    if(angle<0 || angle>270 || angle%90)return Y7_TAG;
    uint64_t word=panelRequest(frame,running,mode);
    if(word==Y7_TAG)return word;
    return word | ((uint64_t)((angle/90+1)%4)<<51);
}
