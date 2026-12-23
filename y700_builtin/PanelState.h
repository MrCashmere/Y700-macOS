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
