# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Build native desktop programs with the upstream board transforms and the macOS SDK."""
from pathlib import Path
import os, subprocess as sp, sys, shutil, re
here=Path(__file__).resolve().parent
src=here.parent
root=src.parent
sys.path.insert(0,str(src/'y700_builtin'))
import service
import y700_release as release
from additions import derived

def run(*args):
    sp.run(args,check=True)

def menu_sources(menu,out,*,experimental,powerkit):
    sources=sorted(menu.glob('*.m'))
    if experimental:
        # This branch ships source only and does not use the upstream updater.
        sources.remove(menu/'UpdateChecker.m')
        sources.remove(menu/'StatusPopoverView.m')
        sources.append(derived(menu/'StatusPopoverView.m',out/'StatusPopoverView.m',[
            ('_titleLabel.stringValue = @"Y700";',f'_titleLabel.stringValue = @"Y700 {release.SERIES}";'),
            ('_authorPill.text = @"Fish_Neko";','_authorPill.text = @"MrCashmere";')
        ]))
        # Keep app-only display configuration in a cancellable process. Use
        # the same signed executable, before NSApplication or its timer starts.
        entry='    @autoreleasepool {\n        for (int i = 1; i < argc; ++i) {'
        sources.remove(menu/'main.m')
        sources.append(derived(menu/'main.m',out/'StatusMain.m',[
            ('https://github.com/miaoyu114514-coder/Y700-macOS','https://github.com/'+release.REPO),
            ('@"miaoyu114514-coder/Y700-macOS\\n"',f'@"{release.REPO}\\n"'),
            ('initWithString:kIdentityNoticePath','initWithString:L(@"about.notices")'),
            ('    [credits appendAttributedString:[[NSAttributedString alloc] initWithString:L(@"about.notices") attributes:base]];',''),
            ('opts[NSAboutPanelOptionApplicationName] = @"Y700-macOS";',
             f'opts[NSAboutPanelOptionApplicationName] = @"{release.LABEL}";'),
            ('static int currentDisplayOrientation(void) {',
             '#include "TouchTools.h"\nstatic int currentDisplayOrientation(void) {'),
            ('    [self buildAdminMenu];','    [self buildAdminMenu];\n    y7StartMonitoring();'),
            ('- (void)applicationWillTerminate:(NSNotification *)notification {',
             '- (void)applicationWillTerminate:(NSNotification *)notification {\n    y7StopMonitoring();'),
            ('- (void)resumeAfterWake {', '- (void)resumeAfterWake {\n    y7ScheduleMirror();'),
            ('- (void)onScreenParametersChange:(NSNotification *)notification {',
             '- (void)onScreenParametersChange:(NSNotification *)notification {\n    y7ScheduleMirror();'),
            ('- (void)refreshTouchMenu {','#include "TouchMenu.inc"\n- (void)refreshTouchMenu {'),
            ('    [self.adminMenu addItem:_keyboardPointerMenuItem];',
             '    [self.adminMenu addItem:_keyboardPointerMenuItem];\n    [self y7AddStatus];'),
            ('    menu.autoenablesItems = NO;\n    if (angle != 0) {',
             '    menu.autoenablesItems = NO;\n'
             '    BOOL panelSource=CGDisplayIsInMirrorSet(d) && !CGDisplayMirrorsDisplay(d);\n'
             '    if (angle != 0) {'),
            ('stringWithFormat:@"Y700MirrorAxes%d", angle',
             'stringWithFormat:panelSource?@"Y700PanelAxes%d":@"Y700MirrorAxes%d", angle'),
            ('stringWithFormat:@"Y700MirrorCrop%d", angle] defaultValue:0',
             'stringWithFormat:panelSource?@"Y700PanelCrop%d":@"Y700MirrorCrop%d", angle] defaultValue:(panelSource?1:0)'),
            ('    _mirrorTouchMenuItem.title = title;',
             '    [self y7AddTools:menu];\n    _mirrorTouchMenuItem.title = title;'),
            (entry,entry.replace('        for (','        if(argc==2 && !strcmp(argv[1],"--y700-panel-source"))'
                                'return y7MirrorMain();\n        for ('))
        ]))
        if powerkit:
            popover=out/'StatusPopoverView.m'
            derived(popover,popover,[
                ('    ErhaiFlippedView *_container;',
                 '    ErhaiFlippedView *_container;\n    NSScrollView *_y7Body;\n    __weak NSView *_y7StatusButton;'),
                ('    [self syncCustomizeControlsFromPrefs];\n    [self relayoutPopover];\n}',
                 '    [self syncCustomizeControlsFromPrefs];\n    [self relayoutPopover];\n'
                 '    [_y7Body.documentView scrollPoint:NSZeroPoint];\n}'),
                ('- (void)relayoutPopover {',
                 '#include "../y700_powerkit/PopoverFit.inc"\n\n- (void)relayoutPopover {'),
                ('_customizeGroup.frame = NSMakeRect(kPadX, contentTop,', '_customizeGroup.frame = NSMakeRect(kPadX, 0,'),
                ('_dashboardGroup.frame = NSMakeRect(kPadX, contentTop,', '_dashboardGroup.frame = NSMakeRect(kPadX, 0,'),
                ('NSSize targetSize = NSMakeSize(kPopoverWidth, totalH);',
                 'NSSize targetSize = NSMakeSize(kPopoverWidth, [self y700MenuHeight:totalH header:contentTop]);'),
            ])
            main=out/'StatusMain.m'
            derived(main,main,[
                ('#import "StatusPopoverView.h"',
                 '#import "StatusPopoverView.h"\n@interface ErhaiStatusPopoverController (Fit)\n'
                 '- (void)y700FitBelow:(NSView *)button;\n@end'),
                ('    _popoverController.owningPopover = self.popover;',
                 '    _popoverController.owningPopover = self.popover;\n    [_popoverController y700FitBelow:btn];'),
                ('    if ([self isSuspended]) return;\n    [self updateStatusBarImage];\n}',
                 '    if ([self isSuspended]) return;\n    [_popoverController y700FitBelow:self.statusItem.button];\n'
                 '    [self updateStatusBarImage];\n}'),
                # Sm8750Torch::setProperties only queues the request. Keep the displayed
                # value until the existing readback, even when that request succeeds.
                ('    [_popoverController updateTorchAvailable:YES lit:(milliamps > 0) milliamps:milliamps];\n',''),
                ('        CFNumberGetValue((CFNumberRef)lv, kCFNumberLongType, &level);',
                 '        if (CFNumberIsFloatType(lv) || !CFNumberGetValue(lv, kCFNumberLongType, &level)) level = 0;'),
                ('    if (level < 2) {','    if (level != 2) {'),
                # publishState writes lit and ma separately. Reject incomplete pairs
                # and check the existing applyTorchMa range before narrowing to int.
                ('''    if (litProp && CFGetTypeID(litProp) == CFBooleanGetTypeID() && litOut) {
        *litOut = CFBooleanGetValue((CFBooleanRef)litProp) ? YES : NO;
    }''', '''    BOOL known = litProp && CFGetTypeID(litProp) == CFBooleanGetTypeID();
    BOOL lit = known && CFBooleanGetValue(litProp);'''),
                ('''    if (maProp && CFGetTypeID(maProp) == CFNumberGetTypeID() && maOut) {
        int ma = 0;
        CFNumberGetValue((CFNumberRef)maProp, kCFNumberIntType, &ma);
        *maOut = ma;
    }
    if (maProp) CFRelease(maProp);
    IOObjectRelease(svc);''', '''    long long ma = 0;
    BOOL valid = known && maProp && CFGetTypeID(maProp) == CFNumberGetTypeID() &&
        !CFNumberIsFloatType(maProp) && CFNumberGetValue(maProp, kCFNumberLongLongType, &ma) &&
        ma >= 0 && ma <= 1000 && lit == (ma > 0);
    if (maProp) CFRelease(maProp);
    IOObjectRelease(svc);
    if (!valid) return NO;
    if (litOut) *litOut = lit;
    if (maOut) *maOut = (int)ma;'''),
                ('#include "TouchTools.h"', '#include "TouchTools.h"\n#include "../y700_powerkit/PowerStatus.h"'),
                ('#include "TouchMenu.inc"', '#include "TouchMenu.inc"\n#include "../y700_powerkit/PowerMenu.inc"'),
                ('    [self y7AddStatus];', '    [self y7AddStatus];\n'
                 '    [self.adminMenu addItemWithTitle:y7Label(@"充电保护与温度", @"Charging & temperatures") '
                 'action:nil keyEquivalent:@""].tag=7322;'),
                ('    [self refreshTouchMenu];','    [self y7RefreshPower];\n    [self refreshTouchMenu];')
            ])
    return sources

def build(out,experimental,*,powerkit=False):
    assert not powerkit or experimental
    out.mkdir(parents=True,exist_ok=True)
    menu=src/'y700-macos/userland/menubar'
    app=out/'ErhaiStatus.app'
    if not app.exists():
        run(root/'bin/7zz','x','-o'+str(out),root/'project.img','opt/erhai/Applications/ErhaiStatus.app')
        shutil.move(out/'opt/erhai/Applications/ErhaiStatus.app',app)
    if experimental:
        release.stage(out)
    sources=menu_sources(menu,out,experimental=experimental,powerkit=powerkit)
    if experimental:
        keys=set(re.findall(r'L\(@"(touch\.\w+)"\)',(here/'TouchTools.h').read_text()+
                             (here/'TouchMenu.inc').read_text()))
        formats={}
    for lang in ('zh-Hans','en'):
        p=Path(lang+'.lproj/Localizable.strings')
        shutil.copyfile(menu/p,app/'Contents/Resources'/p)
        if experimental:
            strings=app/'Contents/Resources'/p
            body=strings.read_text()
            for key,value in (('desc','联想拯救者 Y700 第四代 · TB322FC' if lang=='zh-Hans' else 'Lenovo Legion Y700 Gen 4 · TB322FC'),
                              ('author','MrCashmere · '+('国行适配' if lang=='zh-Hans' else 'TB322FC port')+'  /  Fish_Neko · Y700  /  yzddmr6 · '+('上游' if lang=='zh-Hans' else 'upstream')),
                              ('license',('MrCashmere 标记的独立新增代码适用 MITNC 1.0（MIT No Claude）。上游保留 BSD-2-Clause-Patent 等原许可。'
                                          if lang=='zh-Hans' else 'MITNC 1.0 (MIT No Claude) covers marked, independent MrCashmere additions. Upstream retains BSD-2-Clause-Patent and other original licenses.')),
                              ('project',''),('notices','查看 MITNC 全文与上游声明' if lang=='zh-Hans' else 'Read MITNC and upstream notices')):
                body,n=re.subn(r'^"about\.'+key+r'" = ".*";$',f'"about.{key}" = "{value}";',body,flags=re.M)
                assert n==1,key
            strings.write_text(body)
            extra=(here/f'Touch-{lang}.strings').read_text()
            values=re.findall(r'^"(touch\.\w+)" = "(.*)";$',extra,re.M)
            assert len(values)==len(keys) and {k for k,_ in values}==keys
            for k,v in values:
                spec=re.findall('%[@ud]',v)
                assert formats.setdefault(k,spec)==spec,k
            with (app/'Contents/Resources'/p).open('a') as f:f.write('\n'+extra)
        run('plutil','-lint',app/'Contents/Resources'/p)
    run(sys.executable,'-B',menu/'tests/localization_test.py')
    sdk=sp.check_output(['xcrun','--show-sdk-path'],text=True).strip()
    cc=['/usr/bin/clang','-target','arm64-apple-macos14.0','-isysroot',sdk,'-Oz','-fblocks',
        '-Wall','-Wextra','-Werror','-fobjc-arc','-Wl,-dead_strip','-Wl,-x']
    libs=[x for lib in 'AppKit Foundation CoreFoundation CoreGraphics QuartzCore CoreServices ApplicationServices IOKit'.split()
          for x in ['-framework',lib]]
    binary=app/'Contents/MacOS/ErhaiStatus'
    if experimental:
        cc.append('-DY700_MIRROR_TOUCH')
    usb = powerkit and bool(os.environ.get('Y700_TM03'))
    run(*cc,*(['-DY700_USB_STATUS'] if usb else []),'-I',menu,'-I',here,*sources,*libs,'-o',binary)
    assert (b'Y700DataRoute' in binary.read_bytes()) == usb
    for marker in (b'panel.orient.title',b'panel.orient.lock',b'panel.torch.title',b'sm8750-torch-set',
                   release.REPO.encode() if experimental else b'miaoyu114514-coder/Y700-macOS',b'panel.power.netCell'):
        assert marker in binary.read_bytes(),marker
    run(sys.executable,'-B',service.source/'board-header.py',service.repo/'boards/erhai/board.toml',out/'ErhaiSensorsBoard.h')
    text=service.rotation_source()
    if not experimental:
        # The upstream-only image reuses E's original touch object.
        cc.append('-DY700_E_NATIVE')
    if experimental:
        start='static int boardTick(void){'
        assert text.count('#include "builtin.h"')==1
        header=(service.here/'builtin.h').read_text()
        assert header.count(start)==1
        (out/'builtin.h').write_text(header.replace(start,'#include "cover_agent.h"\n'+start+'\n    y700CoverTick();'))
    (out/'rotate.m').write_text('#import <AppKit/AppKit.h>\n'+text)
    includes=[out,here,service.here,service.a,service.s,service.repo/'drivers/common/include',
              src/'Y700Keyboard/LockKeyboard',src/'y700_native']
    rot=out/'sm8750-rotated'
    run(*cc,*[x for p in includes for x in ['-I',p]],out/'rotate.m',service.a/'AutoRotate.c',
        *(service.s/(s+'.c') for s in ('SensorsPolicy','SensorsOrient','SensorsFixed')),*libs,'-o',rot)
    for p,key in [(rot,'org.erhai.sm8750-rotated'),(binary,'org.erhai.status')]:
        run('codesign','-f','-s','-','-i',key,'--timestamp=none',p)
        run('codesign','--verify','--strict',p)
    assert b'Y700 panel conversion' in rot.read_bytes()
    assert b'_CFRunLoopTimerCreateWithHandler' in rot.read_bytes()
    print('PASS signed status and rotation',binary.stat().st_size,rot.stat().st_size)

if __name__=='__main__':
    build(Path(sys.argv[1]).resolve(),'--experimental' in sys.argv,powerkit='--powerkit' in sys.argv)
