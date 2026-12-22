// SPDX-License-Identifier: MIT
// Narrow declarations for cross-compiling this app with clang/ld64.lld, macOS arm64 ABI.
typedef _Bool BOOL;
#define YES 1
#define NO 0
#define nil ((id)0)
typedef unsigned long U;
typedef long I;
typedef unsigned long long Flags;
typedef struct { double x,y; } Point;
typedef struct { double width,height; } Size;
typedef struct { Point origin; Size size; } Rect;
static inline Rect rect(double x,double y,double w,double h){return (Rect){{x,y},{w,h}};}
extern double floor(double),hypot(double,double);
extern void *dlopen(const char*,int), *dlsym(void*,const char*);
extern int getuid(void),getpid(void);
extern int printf(const char*,...),fflush(void*);
extern void *CGEventCreateKeyboardEvent(void*, unsigned short, _Bool);
extern void CGEventSetFlags(void*,Flags);
extern void CGEventPost(unsigned,void*);
extern void CFRelease(const void*);
extern _Bool CGPreflightPostEventAccess(void), CGRequestPostEventAccess(void);
extern double CGDisplayRotation(unsigned);
extern unsigned CGMainDisplayID(void);
extern double CFAbsoluteTimeGetCurrent(void);
extern void *TISCopyCurrentKeyboardInputSource(void);
extern const void *TISGetInputSourceProperty(void *, const void *);
extern const void *kTISPropertyInputSourceID;
extern void *TISCreateInputSourceList(void *, _Bool);
extern int TISSelectInputSource(void*);
extern long CFArrayGetCount(const void*);
extern const void *CFArrayGetValueAtIndex(const void*,long);
@class NSString, NSWindow, NSView, NSMenu, NSColor, NSMenuItem;
__attribute__((objc_root_class))
@interface NSObject
+ (instancetype)alloc;
+ (instancetype)new;
+ (Class)class;
- (instancetype)init;
- (id)autorelease;
- (id)retain;
- (oneway void)release;
- (BOOL)isKindOfClass:(Class)c;
- (void)performSelector:(SEL)sel withObject:(id)arg afterDelay:(double)time;
@end
@interface NSString:NSObject
+ (id)stringWithUTF8String:(const char*)s;
+ (id)stringWithFormat:(NSString*)s,...;
- (BOOL)isEqualToString:(NSString*)s;
- (BOOL)hasPrefix:(NSString*)s;
- (const char*)UTF8String;
- (void)drawAtPoint:(Point)p withAttributes:(id)attrs;
- (Size)sizeWithAttributes:(id)attrs;
@end
@interface NSArray:NSObject
+ (instancetype)arrayWithObjects:(const id[])o count:(U)n;
@end
@interface NSDictionary:NSObject
+ (instancetype)dictionaryWithObjects:(const id[])o forKeys:(const id[])k count:(U)n;
@end
@interface NSApplication:NSObject
+ (NSApplication*)sharedApplication;
- (void)setDelegate:(id)d;
- (BOOL)setActivationPolicy:(I)p;
- (void)run;
- (void)terminate:(id)s;
- (void)activateIgnoringOtherApps:(BOOL)b;
- (BOOL)isActive;
@end
@interface NSScreen:NSObject
+ (NSScreen*)mainScreen;
- (Rect)frame;
- (Rect)visibleFrame;
@end
@interface NSEvent:NSObject
+ (Point)mouseLocation;
- (Point)locationInWindow;
@end
@interface NSWindow:NSObject
- (id)initWithContentRect:(Rect)r styleMask:(U)m backing:(U)b defer:(BOOL)d;
- (void)setLevel:(I)n;
- (void)setCollectionBehavior:(U)n;
- (void)setBackgroundColor:(NSColor*)c;
- (void)setOpaque:(BOOL)b;
- (void)setHasShadow:(BOOL)b;
- (void)setHidesOnDeactivate:(BOOL)b;
- (void)setReleasedWhenClosed:(BOOL)b;
- (void)setContentView:(NSView*)v;
- (NSView*)contentView;
- (void)setFrame:(Rect)r display:(BOOL)b;
- (void)setFrameOrigin:(Point)p;
- (Rect)frame;
- (void)setAlphaValue:(double)value;
- (void)setIgnoresMouseEvents:(BOOL)ignore;
- (void)makeKeyAndOrderFront:(id)sender;
- (void)orderFrontRegardless;
- (void)orderOut:(id)x;
- (BOOL)isVisible;
@end
@interface NSPanel:NSWindow
- (void)setFloatingPanel:(BOOL)b;
- (void)setBecomesKeyOnlyIfNeeded:(BOOL)b;
@end
@interface NSView:NSObject
- (instancetype)initWithFrame:(Rect)frame;
- (NSWindow*)window;
- (void)setNeedsDisplay:(BOOL)y;
- (Rect)bounds;
- (Point)convertPoint:(Point)p fromView:(NSView*)v;
@end
@interface NSColor:NSObject
+ (NSColor*)clearColor;
+ (NSColor*)colorWithSRGBRed:(double)r green:(double)g blue:(double)b alpha:(double)a;
- (void)setFill;
@end
@interface NSBezierPath:NSObject
+ (NSBezierPath*)bezierPathWithRoundedRect:(Rect)r xRadius:(double)x yRadius:(double)y;
- (void)fill;
@end
@interface NSFont:NSObject
+ (NSFont*)systemFontOfSize:(double)s weight:(double)w;
@end
extern NSString * const NSForegroundColorAttributeName, *const NSFontAttributeName;
@interface NSImage:NSObject
+ (instancetype)imageWithSystemSymbolName:(NSString*)name accessibilityDescription:(NSString*)description;
- (void)setTemplate:(BOOL)flag;
@end
@interface NSStatusBarButton:NSObject
- (void)setTitle:(NSString*)title;
- (void)setImage:(NSImage*)image;
@end
@interface NSStatusBar:NSObject
+ (NSStatusBar*)systemStatusBar;
- (id)statusItemWithLength:(double)length;
@end
@interface NSStatusItem:NSObject
- (NSStatusBarButton*)button;
- (void)setMenu:(NSMenu*)m;
@end
@interface NSMenu:NSObject
- (NSMenuItem*)addItemWithTitle:(NSString*)s action:(SEL)a keyEquivalent:(NSString*)key;
- (void)addItem:(NSMenuItem*)item;
@end
@interface NSMenuItem:NSObject
+ (NSMenuItem*)separatorItem;
- (void)setTitle:(NSString*)s;
- (void)setTarget:(id)x;
@end
@interface NSTimer:NSObject
+ (NSTimer*)scheduledTimerWithTimeInterval:(double)t target:(id)obj selector:(SEL)sel userInfo:(id)info repeats:(BOOL)yes;
- (void)invalidate;
@end
@interface NSPipe:NSObject
- (id)fileHandleForWriting;
@end
@interface NSFileHandle:NSObject
- (void)closeFile;
- (id)readDataToEndOfFile;
+ (NSFileHandle*)fileHandleWithStandardInput;
@end
@interface NSBundle:NSObject
+ (NSBundle*)mainBundle;
- (NSString*)executablePath;
@end
@interface NSThread:NSObject
+ (void)sleepForTimeInterval:(double)seconds;
@end
@interface NSTask:NSObject
- (void)setStandardInput:(id)handle;
- (void)setLaunchPath:(NSString*)p;
- (void)setArguments:(NSArray*)args;
- (void)launch;
- (void)waitUntilExit;
- (int)terminationStatus;
@end
@interface NSRunningApplication:NSObject
- (BOOL)activateWithOptions:(U)options;
- (BOOL)isActive;
- (BOOL)isTerminated;
@end
@interface NSWorkspace:NSObject
+ (NSWorkspace*)sharedWorkspace;
- (NSRunningApplication*)frontmostApplication;
- (BOOL)openURL:(id)u;
@end
@interface NSURL:NSObject
+ (id)URLWithString:(NSString*)s;
@end
