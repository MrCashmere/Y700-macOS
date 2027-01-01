// SPDX-License-Identifier: MIT
#import "AppKitMinimal.h"
#include "keys.h"

static NSApplication *app;
static NSPanel *panel;
static NSPanel *inputRefresh;
static BOOL small, landscape, allowed, hidden, nativeMode, caps;
static Flags mods;
static const Flags sh=1u<<17, ctrl=1u<<18, alt=1u<<19, cmd=1u<<20;
static NSStatusItem *status;
static NSTask *watch;
static NSPipe *pipeToWatch;
static BOOL (*uaEnabled)(void), (*switchEnabled)(void);
static void (*uaSet)(BOOL,BOOL,BOOL,BOOL);
static NSString *service;
static BOOL signalAgent(NSString *sig, NSString *target) {
    NSTask *t=[NSTask new];
    [t setLaunchPath:@"/bin/launchctl"];
    [t setArguments:@[@"kill",sig,target]];
    [t launch]; [t waitUntilExit];
    int rc=[t terminationStatus]; [t release]; return rc==0;
}
// Never wait for launchctl, the native panel or a child process on the UI thread.
// Pipe EOF ends this helper even if the main app terminates unexpectedly.
static void setupUA(void);
static int session(void){
    setupUA();
    if(!uaSet || !uaEnabled || !switchEnabled || switchEnabled())return 1;
    BOOL wasOn=uaEnabled();
    if(!signalAgent(@"SIGSTOP",service))return 1;
    @try {
        if(wasOn){
            uaSet(NO,NO,YES,YES);
            [NSThread sleepForTimeInterval:1.25];
            if(!uaEnabled() && !switchEnabled()){
                NSString *owner=[NSString stringWithFormat:@"gui/%d/com.apple.AssistiveControl",getuid()];
                signalAgent(@"SIGTERM",owner);
            }
        }
        [[NSFileHandle fileHandleWithStandardInput] readDataToEndOfFile];
    } @finally {
        signalAgent(@"SIGCONT",service);
        if(wasOn && !switchEnabled()){
            NSTask *restore=[NSTask new];
            [restore setLaunchPath:@"/opt/erhai/libexec/erhai-osk"];
            [restore setArguments:@[@"--once"]];
            [restore launch];[restore waitUntilExit];[restore release];
        }
    }
    return 0;
}
static BOOL borrow(void) {
    if(watch) return YES;
    if(!uaSet||!uaEnabled||!switchEnabled||switchEnabled())return NO;
    pipeToWatch=[NSPipe new];watch=[NSTask new];
    [watch setLaunchPath:[[NSBundle mainBundle] executablePath]];
    [watch setArguments:@[@"--panel-session"]];
    [watch setStandardInput:pipeToWatch];[watch launch];
    return YES;
}
static void giveBack(void){
    if(!watch)return;
    [[pipeToWatch fileHandleForWriting] closeFile];
    [watch release];watch=nil;[pipeToWatch release];pipeToWatch=nil;
}
static void setupUA(void){
    void *h=dlopen("/System/Library/PrivateFrameworks/UniversalAccess.framework/Frameworks/UniversalAccessCore.framework/UniversalAccessCore",2);
    if(h){uaEnabled=dlsym(h,"UAVirtualKeyboardIsEnabled");uaSet=dlsym(h,"UAVirtualKeyboardSetEnabled");switchEnabled=dlsym(h,"UASwitchControlIsEnabled");}
    service=[[NSString stringWithFormat:@"gui/%d/org.erhai.osk",getuid()] retain];
}
static Flags flag(unsigned c){return c==SHIFT?sh:c==CTRL?ctrl:c==OPT?alt:c==CMD?cmd:0;}
static void key(unsigned code, BOOL down, Flags f){
    void *e=CGEventCreateKeyboardEvent(0,(unsigned short)code,down);
    if(e){CGEventSetFlags(e,f);CGEventPost(0,e);CFRelease(e);}
}
static void postKey(unsigned code,Flags f){
    if([inputRefresh isVisible])[inputRefresh orderOut:nil];
    const unsigned codes[]={56,59,58,55};
    const Flags flags[]={sh,ctrl,alt,cmd};
    Flags live=0;
    for(int j=0;j<4;j++)if(f&flags[j]){live|=flags[j];key(codes[j],YES,live);}
    key(code,YES,f);key(code,NO,f);
    for(int j=3;j>=0;j--)if(f&flags[j]){live&=~flags[j];key(codes[j],NO,live);}
}
// On the first transition into SCIM after launch, returning just key-window
// focus can leave the previous app using ABC. Return application focus too.
// Only hold the user's own panel taps during that brief transition. Never
// deliver them to a different foreground app or after a failed handoff.
static NSRunningApplication *recipient;
static BOOL pinyinReady;
static struct {unsigned code;Flags flags;} waiting[4];
static unsigned nWaiting;
static void endHandoff(BOOL deliver){
    BOOL send=deliver && [recipient isActive] && allowed && watch && [panel isVisible];
    for(unsigned i=0;i<nWaiting;i++){
        if(send && [recipient isActive])postKey(waiting[i].code,waiting[i].flags);
        waiting[i].code=0;waiting[i].flags=0;
    }
    nWaiting=0;
    [recipient release];recipient=nil;
}
static void sendKey(unsigned code,Flags f){
    if(!recipient){postKey(code,f);return;}
    if(nWaiting<4){waiting[nWaiting].code=code;waiting[nWaiting++].flags=f;}
}
@interface InputHandoff:NSObject
@end
@implementation InputHandoff
- (void)finish:(id)sender{
    pinyinReady=[recipient isActive];
    endHandoff(pinyinReady);
}
- (void)restore:(id)sender{
    if([inputRefresh isVisible])[inputRefresh orderOut:nil];
    if([recipient isTerminated] || (![app isActive] && ![recipient isActive])){
        endHandoff(NO);return;
    }
    if([app isActive])[recipient activateWithOptions:2];
    [self performSelector:@selector(finish:) withObject:nil afterDelay:.065];
}
@end
static NSString *sourceID(void *s){return s?(NSString*)TISGetInputSourceProperty(s,kTISPropertyInputSourceID):nil;}
// Some search fields keep processing the previous layout after TIS reports
// the new source. Briefly yield key focus and return it through AppKit.
// The nonactivating panel has no editor and never reads the target field.
static void refreshInputContext(void){
    if(!inputRefresh){
        Rect r=[panel frame];
        inputRefresh=[[NSPanel alloc] initWithContentRect:rect(r.origin.x,r.origin.y,2,2)
                                                styleMask:129 backing:2 defer:NO];
        [inputRefresh setReleasedWhenClosed:NO];
        [inputRefresh setIgnoresMouseEvents:YES];
        [inputRefresh setAlphaValue:0];
        [inputRefresh setHidesOnDeactivate:NO];
        [inputRefresh setCollectionBehavior:1|256];
    }
    [inputRefresh makeKeyAndOrderFront:nil];
    [inputRefresh performSelector:@selector(orderOut:) withObject:nil afterDelay:.085];
}
static void toggleLanguage(void){
    if(recipient)return;
    NSRunningApplication *previous=[[NSWorkspace sharedWorkspace] frontmostApplication];
    BOOL external=previous && ![app isActive];
    void *cur=TISCopyCurrentKeyboardInputSource(),*list=TISCreateInputSourceList(0,NO);
    NSString *target=[sourceID(cur) hasPrefix:@"com.apple.inputmethod.SCIM"]?@"com.apple.keylayout.ABC":@"com.apple.inputmethod.SCIM.ITABC";
    BOOL ok=NO;
    if(list)for(long i=0;i<CFArrayGetCount(list);i++){
        void *s=(void*)CFArrayGetValueAtIndex(list,i);
        if([sourceID(s) isEqualToString:target]) {ok=TISSelectInputSource(s)==0;break;}
    }
    if(cur)CFRelease(cur);
    if(list)CFRelease(list);
    if(!ok){sendKey(49,ctrl);return;}
    refreshInputContext();
    if(!pinyinReady && external && [target hasPrefix:@"com.apple.inputmethod.SCIM"]){
        recipient=[previous retain];
        [app activateIgnoringOtherApps:YES];
        InputHandoff *handoff=[InputHandoff new];
        [handoff performSelector:@selector(restore:) withObject:nil afterDelay:.115];
        [handoff release];
    }
}
static NSColor *rgb(unsigned c){return [NSColor colorWithSRGBRed:(c>>16)/255.0 green:((c>>8)&255)/255.0 blue:(c&255)/255.0 alpha:1];}
static void fill(Rect r,double rad,unsigned c){
    [rgb(c) setFill];[[NSBezierPath bezierPathWithRoundedRect:r xRadius:rad yRadius:rad] fill];
}
static void text(NSString *s,Rect r,double font,unsigned c){
    NSDictionary *a=@{NSFontAttributeName:[NSFont systemFontOfSize:font weight:0.23],NSForegroundColorAttributeName:rgb(c)};
    Size z=[s sizeWithAttributes:a];
    [s drawAtPoint:(Point){floor(r.origin.x+(r.size.width-z.width)/2),floor(r.origin.y+(r.size.height-z.height)/2)} withAttributes:a];
}
static BOOL inside(Point p,Rect r){
    return p.x>=r.origin.x && p.x<r.origin.x+r.size.width && p.y>=r.origin.y && p.y<r.origin.y+r.size.height;
}
static double limit(double x,double lo,double hi){return x<lo?lo:x>hi?hi:x;}
static BOOL layout(void){
    NSScreen *screen=[NSScreen mainScreen];
    Rect frame;
    if(!screen || !keyboardPanelFrame([screen visibleFrame],small,&frame))return NO;
    [panel setFrame:frame display:YES];
    return YES;
}
static void accessSettings(void){
    [[NSWorkspace sharedWorkspace] openURL:[NSURL URLWithString:@"x-apple.systempreferences:com.apple.preference.security?Privacy_Accessibility"]];
}
@interface PadPanel:NSPanel @end
@implementation PadPanel
- (BOOL)canBecomeKeyWindow{return NO;}
- (BOOL)canBecomeMainWindow{return NO;}
@end

@interface Pad:NSView{
    int downIndex;
    unsigned downCode;
    Point drag,origin;
    NSTimer *repeat;
    BOOL repeating;
}
- (void)reset;
@end
static int element(Rect b,Point p,BOOL draw,int active,unsigned *code) {
    double w=b.size.width,h=b.size.height,dx=(w-20)/15,dy=(h-56)/5;
    if(draw){
        fill(b,19,0x202533);
        fill(rect(w/2-38,h-26,76,5),2.5,0x7e879a);
        text(@"Y700",rect(13,h-42,64,37),15,0xa0b7eb);
    }
    Rect hide=rect(w-88,h-40,74,33),resize=rect(w-176,h-40,78,33);
    if(draw){
        fill(hide,9,0x424c60);text(@"收起",hide,15,0xffffff);
        fill(resize,9,0x343d50);text(small?@"放大":@"缩小",resize,15,0xd6e2ff);
    }
    if(inside(p,hide)){*code=HIDE;return 101;}
    if(inside(p,resize)){*code=SMALL;return 102;}
    if(p.y>=h-45){*code=GRIP;return 100;}
    if(!allowed || !watch){
        Rect r=rect(10,10,w-20,h-55);
        if(draw){
            text(!allowed?@"在「辅助功能」中允许 Y700 Keyboard 输入":@"原生键盘正在使用中",r,20,0xffffff);
            text(!allowed?@"轻点这里打开设置":@"在菜单栏选择原生键盘或退出",rect(0,h/2-87,w,40),16,0xaac9ff);
        }
        *code=GRANT;return 103;
    }
    int idx=0;
    for(int i=0;i<5;i++){
        double x=10;
        for(int j=0;rows[i][j].base;j++){
            Key k=rows[i][j]; idx++;
            Rect hit=rect(x,h-45-(i+1)*dy,dx*k.units,dy);x+=hit.size.width;
            if(!draw && inside(p,hit)){*code=k.code;return idx;}
            if(!draw)continue;
            BOOL sel=active==idx || (mods&flag(k.code)) || (k.code==CAPS && caps);
            BOOL special=k.code>=200||k.code==48||k.code==51||k.code==53||k.code>=123;
            unsigned color=sel?0x7bafff:k.code==36?0x3d73e1:special?0x49556c:0xf2f5fc;
            Rect r=rect(hit.origin.x+3,hit.origin.y+3,hit.size.width-6,hit.size.height-6);
            fill(r,9,special||k.code==36?0x111724:0x9ba8bd);r.origin.y+=2;r.size.height-=2;
            fill(r,9,color);
            NSString *label=[NSString stringWithUTF8String:(k.shift && (mods&sh))?k.shift:k.base];
            text(label,r,limit(dx*(k.units>1.2?.235:.32),14,24),
                 (special||k.code==36)&&!sel?0xffffff:0x182235);
        }
    }
    *code=0;return -1;
}
@implementation Pad
- (BOOL)acceptsFirstMouse:(NSEvent*)e{return YES;}
- (BOOL)acceptsFirstResponder{return NO;}
- (void)drawRect:(Rect)r {unsigned c;element([self bounds],(Point){-1,-1},YES,downIndex,&c);}
- (void)stopTimer{if(repeat){[repeat invalidate];[repeat release];repeat=nil;}}
- (void)reset{[self stopTimer];repeating=NO;downIndex=-1;downCode=0;mods=0;caps=NO;[self setNeedsDisplay:YES];}
- (int)indexAt:(NSEvent*)e code:(unsigned*)code{
    Point p=[self convertPoint:[e locationInWindow] fromView:nil];
    return element([self bounds],p,NO,-1,code);
}
- (void)tick:(NSTimer*)sender{
    if(!repeating){
        [self stopTimer];repeating=YES;
        repeat=[[NSTimer scheduledTimerWithTimeInterval:.076 target:self selector:@selector(tick:) userInfo:nil repeats:YES] retain];
    }
    if(downIndex>0 && [panel isVisible] && allowed)sendKey(downCode,mods);
    else [self stopTimer];
}
- (void)mouseDown:(NSEvent*)e{
    [self stopTimer];repeating=NO;
    downIndex=[self indexAt:e code:&downCode];
    if(downCode==GRIP){drag=[NSEvent mouseLocation];origin=[panel frame].origin;}
    if(downCode==51 || (downCode>=123 && downCode<=126))
        repeat=[[NSTimer scheduledTimerWithTimeInterval:.46 target:self selector:@selector(tick:) userInfo:nil repeats:NO] retain];
    [self setNeedsDisplay:YES];
}
- (void)mouseDragged:(NSEvent*)e{
    if(downCode==GRIP){
        Point m=[NSEvent mouseLocation];
        Rect f=[[NSScreen mainScreen] visibleFrame], b=[panel frame];
        Point requested={origin.x+m.x-drag.x,origin.y+m.y-drag.y},position;
        if(keyboardDragOrigin(f,b,requested,&position))[panel setFrameOrigin:position];
        else {
            [self reset];
            if(!layout()){[panel orderOut:nil];giveBack();}
        }
    }else{
        unsigned code;
        if([self indexAt:e code:&code]!=downIndex){[self stopTimer];downIndex=-1;[self setNeedsDisplay:YES];}
    }
}
- (void)mouseUp:(NSEvent*)e{
    [self stopTimer];unsigned k;
    int hit=[self indexAt:e code:&k];
    if(hit==downIndex && hit>0 && !repeating){
        if(k==HIDE){hidden=YES;[self reset];[panel orderOut:nil];}
        else if(k==SMALL){
            small=!small;
            if(!layout()){[self reset];[panel orderOut:nil];giveBack();}
        }
        else if(k==GRANT){if(!allowed)accessSettings();}
        else if(k==CAPS)caps=!caps;
        else if(flag(k))mods^=flag(k);
        else if(k==LANG){toggleLanguage();mods=0;}
        else if(k<128 && allowed && watch){
            BOOL letter=(k<=9 || (k>=11 && k<=17) || k==31 || k==32 || k==34 || k==35 || k==37 || k==38 || k==40 || k==45 || k==46);
            sendKey(k,mods^((letter && caps)?sh:0));mods=0;
        }
    }
    repeating=NO;downCode=0;downIndex=-1;[self setNeedsDisplay:YES];
}
@end

@interface Controller:NSObject
- (void)sync;
@end
@implementation Controller
- (void)sync{
    Rect f=[[NSScreen mainScreen] frame];
    landscape=f.size.width>f.size.height;
    allowed=CGPreflightPostEventAccess();
    if(!landscape || nativeMode || (switchEnabled && switchEnabled())){
        [(Pad*)[panel contentView] reset];[panel orderOut:nil];giveBack();return;
    }
    if(!layout()){
        [(Pad*)[panel contentView] reset];[panel orderOut:nil];giveBack();return;
    }
    if(allowed)borrow();else giveBack();
    [(Pad*)[panel contentView] reset];
    if(!hidden)[panel orderFrontRegardless];
}
- (void)poll:(NSTimer*)timer{
    if(allowed!=CGPreflightPostEventAccess()) [self sync];
}
- (void)applicationDidChangeScreenParameters:(id)note {
    if(panel)[self performSelector:@selector(sync) withObject:nil afterDelay:.25];
}
- (void)show:(id)sender{hidden=NO;nativeMode=NO;[self sync];}
- (void)native:(id)sender{nativeMode=YES;[self sync];}
- (void)privacy:(id)sender{accessSettings();}
- (void)quit:(id)sender{[app terminate:nil];}
- (void)applicationWillTerminate:(id)note{endHandoff(NO);[inputRefresh orderOut:nil];giveBack();}
- (void)applicationDidFinishLaunching:(id)note{
    setupUA();
    panel=[[PadPanel alloc] initWithContentRect:rect(0,0,800,340) styleMask:128 backing:2 defer:NO];
    [panel setReleasedWhenClosed:NO];[panel setOpaque:NO];[panel setBackgroundColor:[NSColor clearColor]];
    [panel setHidesOnDeactivate:NO];[panel setFloatingPanel:YES];[panel setBecomesKeyOnlyIfNeeded:YES];
    [panel setCollectionBehavior:1|256];[panel setHasShadow:YES];[panel setLevel:10];
    Pad *keys=[[Pad alloc] initWithFrame:rect(0,0,800,340)];[panel setContentView:keys];[keys release];
    status=[[[NSStatusBar systemStatusBar] statusItemWithLength:-2] retain]; // NSSquareStatusItemLength
    NSImage *icon=[NSImage imageWithSystemSymbolName:@"keyboard" accessibilityDescription:@"Y700 Keyboard"];
    [[status button] setTitle:icon?@"":@"⌨︎"];
    if(icon){
        [icon setTemplate:YES];
        [[status button] setImage:icon];
    }
    NSMenu *m=[NSMenu new];
    [[m addItemWithTitle:@"显示横屏键盘" action:@selector(show:) keyEquivalent:@""] setTarget:self];
    [[m addItemWithTitle:@"切回系统键盘" action:@selector(native:) keyEquivalent:@""] setTarget:self];
    [[m addItemWithTitle:@"辅助功能设置…" action:@selector(privacy:) keyEquivalent:@""] setTarget:self];
    [m addItem:[NSMenuItem separatorItem]];
    [[m addItemWithTitle:@"退出并恢复系统键盘" action:@selector(quit:) keyEquivalent:@""] setTarget:self];
    [status setMenu:m];[m release];
    [self sync];
    [NSTimer scheduledTimerWithTimeInterval:1 target:self selector:@selector(poll:) userInfo:nil repeats:YES];
    if(!allowed && landscape)CGRequestPostEventAccess();
}
@end
int main(int argc,char **argv){
    @autoreleasepool{
        if(argc==2 && [[NSString stringWithUTF8String:argv[1]] isEqualToString:@"--panel-session"])return session();
        app=[NSApplication sharedApplication];[app setActivationPolicy:1];
        Controller *c=[Controller new];[app setDelegate:c];[app run];
        giveBack();[c release];
    }
    return 0;
}
