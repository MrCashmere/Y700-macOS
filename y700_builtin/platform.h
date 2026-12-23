// SPDX-License-Identifier: BSD-2-Clause-Patent
// Desktop CoreGraphics declarations for the cross-build with local Darwin headers.
#pragma once
#include <CoreFoundation/CoreFoundation.h>
#include <CoreGraphics/CoreGraphics.h>
#ifdef __OBJC__
#import <Foundation/Foundation.h>
// The cross-build uses Darwin headers without AppKit. The macOS service
// links to the public NSRunningApplication API, not accessibility or AX.
@interface NSRunningApplication : NSObject
+ (NSArray<NSRunningApplication *> *)runningApplicationsWithBundleIdentifier:(NSString *)identifier;
- (BOOL)isTerminated;
- (BOOL)isHidden;
- (BOOL)isFinishedLaunching;
@end
#endif
#if !defined(__CGDIRECTDISPLAY_H__) && !defined(CG_DIRECT_DISPLAY_H_)
typedef uint32_t CGDirectDisplayID,CGDisplayChangeSummaryFlags;
#define kCGNullDirectDisplay 0
#define kCGDisplayBeginConfigurationFlag 1
#define kCGSessionOnConsoleKey CFSTR("kCGSSessionOnConsoleKey")
extern CGDirectDisplayID CGMainDisplayID(void);
extern CGError CGGetOnlineDisplayList(uint32_t,CGDirectDisplayID *,uint32_t *);
extern CGError CGGetActiveDisplayList(uint32_t,CGDirectDisplayID *,uint32_t *);
extern uint32_t CGDisplayIsAsleep(CGDirectDisplayID),CGDisplayIsBuiltin(CGDirectDisplayID);
extern uint32_t CGDisplayIsActive(CGDirectDisplayID),CGDisplayIsInMirrorSet(CGDirectDisplayID);
extern CGDirectDisplayID CGDisplayMirrorsDisplay(CGDirectDisplayID);
extern uint32_t CGDisplayVendorNumber(CGDirectDisplayID),CGDisplayModelNumber(CGDirectDisplayID);
extern CGRect CGDisplayBounds(CGDirectDisplayID);
extern double CGDisplayRotation(CGDirectDisplayID);
extern CFDictionaryRef CGSessionCopyCurrentDictionary(void);
extern CGError CGDisplayRegisterReconfigurationCallback(void (*)(CGDirectDisplayID,CGDisplayChangeSummaryFlags,void *),void *);
#endif
