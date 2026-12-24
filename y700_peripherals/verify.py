#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Read final files from disk and compare the two candidates to the pinned E image."""
from pathlib import Path
import baseline_graphics as metal
import y700_release as release
from project import perf, perf_job
import os, struct, tempfile, subprocess as sp
from project import root, original, digest, sha, gate, packed, unpack, extract, identity, replacements, artifacts

def verify_usb(kc, flags):
    for key in (b'yuh=1',b'yhh=6',b'yha=1'):
        if flags.count(key)!=1:raise ValueError(f'USB boot argument {key!r}')
    for key in (b'sm8750-usb-handoff',b'sm8750-usb-domain',b'yuh',b'yhh'):
        if kc.count(b'\0'+key+b'\0')!=2:
            raise ValueError(f'USB host/device interface mismatch for {key!r}')
    for tag in (b'Y700 host: refused', b'Y700 handoff: quiesced', b'Y700 PTN3222: host=',
                b'Y700 FSA4480 addr=', b'Y700 DIO4480 port ', b'Y700 dock: ms=',
                b'Y700 DP: event=', b'Y700 DP: cold-com idle=', b'cold-com-readback',
                b'Y700 DP: blocks=%u edid=%u vic16=%u train=%u attempts=%u',
                b'Y700 DP: menu=',b'Y700 DP applied generation',b'DPCatalogGeneration',
                b'Y700 D/F USB: %s PORTSC=',b'Y700DPAudio',b'DisplayPort LPCM 48 kHz',
                b'DisplayPort Audio',b'DPU DSC8 FEC',b'dsc8-fec-pps',b' DSC 8 bpp',
                b'USB host confirmed port='):
        if tag not in kc:raise ValueError(f'missing {tag!r}')

def inspect(base,kind,baseline,seed,layers,d):
    full=kind=='combined'
    out=base/kind
    dest=out/'EFI/DARWIN'
    with (out/'SHA256SUMS').open() as f:
        lines=f.readlines()
    assert len(lines)==2
    for name,entry in zip(('BOOT.BIN','erhai-sensors.pack'),lines):
        assert f'{sha((dest/name).read_bytes())}  EFI/DARWIN/{name}\n'==entry
    assert (dest/'erhai-sensors.pack').read_bytes()==(base/'private/erhai-sensors.pack').read_bytes()
    boot=dest/'BOOT.BIN'
    with boot.open('rb') as f:
        header=f.read(1040)
    assert sum(struct.unpack_from('<4I',header))+1040==boot.stat().st_size
    kc,tree,rd,tc=gate.payload(boot)
    off=tree.index(b'erhai-boot-args'.ljust(32,b'\0'))+32
    length,=struct.unpack_from('<I',tree,off)
    tail=tree[off+4:off+4+length]
    assert tail[-1:]==b'\0'
    head=header[16:].rstrip(b'\0')
    assert len(head)<896 and b'sm8750-rotate=3' in head.split()
    assert head+b' '+tail[:-1]==(out/'boot-args.txt').read_bytes().strip()
    flags=(head+b' '+tail[:-1]).split()
    if full:verify_usb(kc, flags)
    for token in b'ys=1 sm8750-sleep-state=2 sm8750-sleep=1 sm8750-sensors=4 sm8750-torch=2 native-ufs-suspend=1 sm8750-gpu-suspend=1'.split():
        assert flags.count(token)==1
    for token in ('Sm8750Sensors','Sm8750Torch','Y700Sdhc: resume','Y700Aks: empty-password',
                  'ADC1/ADC2 and DEC0/DEC1 active','Y700RefreshDPU:','Y700Native: auxiliary','Y700 UCSI: sibling'):
        assert token.encode() in kc,token
    for token in ('Y700 Hall:', 'y700_haptic_result','Y700 AW86937','Y700 FSA4480','Y700ExternalDisplay',
                  'Y700 handoff: quiesced=', 'Y700 supply: input=', 'Y700 PAN: port=',
                  'Y700 DP: registered', 'Y700 Hall: subscribe', 'ShortPortVoltageUV',
                  'org.erhai.driver.Sm8750Camera','org.erhai.driver.Sm8750Dp\x00','USB-C Headphones'):
        assert (token.encode() in kc)==full,token
    assert gate.modules(tc)[1:]==layers
    parts=packed.split(rd)
    assert parts==[seed,(out/'project.packed').read_bytes()]
    assert tc==(out/'project.trustcache').read_bytes()
    image=d/f'{kind}.img'
    image.write_bytes(unpack(parts[1]))
    if full:
        import project_owner
        project_owner.verify(image)
    folder=d/kind
    actual=extract(image,folder)
    expected=dict(baseline)
    files=replacements(base/('apps-exp' if full else 'apps'),base/'camera/install' if full else None)
    for name,p in files.items():
        expected[name]=sha(p.read_bytes())
        stream=name+':com.apple.provenance'
        if stream not in expected and stream in actual:
            actual.pop(stream)
            (folder/stream).unlink()
    assert actual==expected
    trusted=gate.trusted(tc)
    signable=0
    for name in actual:
        f=folder/name
        with f.open('rb') as handle:
            if handle.read(4)!=bytes.fromhex('cffaedfe'):continue
        if name in files:sp.run(['codesign','--verify','--strict',f],check=True)
        assert identity(f) in trusted,name
        signable+=1
    assert signable>=5
    home=folder/'opt/erhai'
    app=home/'Applications/ErhaiStatus.app/Contents'
    for lang in ['en','zh-Hans']:
        body=(app/f'Resources/{lang}.lproj/Localizable.strings').read_text()
        for item in 'orient.0 orient.90 orient.180 orient.270 orient.lock torch.off torch.low torch.med torch.high'.split():
            assert f'"panel.{item}"' in body
        if full:
            for item in ('touch.report','touch.prefer','admin.keyboardPointer','touch.cursor','touch.counts'):
                assert f'"{item}"' in body,item
            assert '"touch.keyboard"' not in body
            for key in ('MrCashmere','MITNC 1.0','MIT No Claude','Fish_Neko','yzddmr6','TB322FC','BSD-2-Clause-Patent'):
                assert key in body,key
    rotation=(home/'libexec/sm8750-rotated').read_bytes()
    assert b'Y700 panel conversion' in rotation and b'_CFRunLoopTimerCreateWithHandler' in rotation
    assert (b'machdep.y700_lid' in rotation)==full
    if full:
        metal.check(folder)
        graphic_files={k:v for k,v in actual.items() if k.startswith(metal.extensions)}
        assert graphic_files=={k:v for k,v in baseline.items() if k.startswith(metal.extensions)}
        for old in (metal.legacy, metal.extensions+metal.plugin):
            assert identity(d/'E'/old) in trusted and actual[old]==baseline[old]
        assert not (folder/metal.extensions/metal.marker).exists()
        assert identity(folder/perf) in trusted
        import plistlib
        release.check_collection(kc)
        meta=folder/release.IDENTITY
        revision=release.read_version(meta/'VERSION')
        info=plistlib.loads((app/'Info.plist').read_bytes())
        assert info['CFBundleVersion']==info['CFBundleShortVersionString']==release.VERSION
        assert info['Y700Release']==release.SERIES
        assert info['Y700ProjectURL']=='https://github.com/'+release.REPO
        notice=(meta/'NOTICE').read_bytes()
        assert release.LICENSE.read_bytes() in notice
        assert notice.endswith((release.ROOT/'y700-macos/NOTICE').read_bytes())
        _,base_tree,_,_=gate.payload(original)
        # The boot-args property was checked above. Verify the rest of the
        # tree without importing the linker or sharing its boot-args code.
        def without_args(data):
            key=b'erhai-boot-args'.ljust(32,b'\0')
            assert data.count(key)==1
            start=data.index(key)+32
            size,=struct.unpack_from('<I',data,start)
            end=start+4+((size+3)&~3)
            assert 0<size and end<=len(data)
            return data[:start]+data[end:]
        assert len(tree)==len(base_tree)
        assert without_args(tree)==without_args(release.stamp_tree(base_tree,revision))
        print('PASS project, firmware, About, license and revision',release.firmware(revision)[:-1].decode())
        job=plistlib.loads((folder/perf_job).read_bytes())
        assert job['ProgramArguments'][0]=='/'+perf and job['Label']=='local.y700.perf'
        assert b'NativeAdrenoMetalDevice' in kc and b'sm8750_dpu_idle_counts' in kc
        print('PASS original desktop Metal and Turnip, no experimental graphics, perf job and signatures')
        for symbol in (b'_CGDisplayIsInMirrorSet',b'_CGDisplayMirrorsDisplay',b'_CGDisplayBounds'):
            assert symbol in rotation,symbol
        assert b'R3.3 keyboard and mirror viewport' in kc and b'Y700Native: mirror=' in kc
        assert b'Y700Native: starts direct=' in kc and b'Y700Native: keyboard-route=' in kc
        menu=(app/'MacOS/ErhaiStatus').read_bytes()
        for mark in (b'Y700DPOutput', b'wide-tu-budget', b'wide-rcg-readback',
                     b'p0-bus-readback', b'ext-scanout-bpp', b'ext-scanout-stride',
                     b'2ppc/LM4+5', b'FB 565', b'FB 8888'):
            assert mark in kc,mark
        assert b'Y700DPOutput' in menu
        assert release.LABEL.encode() in menu and release.REPO.encode() in menu
        assert b'miaoyu114514-coder/Y700-macOS' not in menu and b'api.github.com/repos/yzddmr6/' not in menu
        print('PASS DP dual-pixel clock checks, split DPU, RGB565 scanout and local active-mode display')
        for key in (b'Y700MirrorAxes%d',b'Y700MirrorCrop%d',b'Y700KeyboardPointerDisabled',
                    b'Y700PanelAxes%d',b'Y700PanelCrop%d'):
            assert key in rotation and key in menu,key
        # R3.3 reads the accessibility keyboard's saved PanelFrame on a
        # single active display. The mirror viewport has its own channel.
        for marker in (b'PanelFrame',b'virtualKeyboardOnOff',b'_CGGetActiveDisplayList'):
            assert marker in rotation,marker
        assert b'_CGWindowListCopyWindowInfo' not in rotation
        assert b'Y700KeyboardDesktop' not in rotation and b'Y700KeyboardDesktop' not in menu
        for name in (b'y700_cursor_path',b'y700_touch_path'):
            assert name+b'\0' in kc and b'machdep.'+name+b'\0' in menu,name
        for marker in (b'--y700-panel-source',b'Y700DisablePanelSource',
                       b'_CGDisplayRegisterReconfigurationCallback',b'_CGDisplayRemoveReconfigurationCallback',
                       b'_CGConfigureDisplayMirrorOfDisplay',
                       b'_CGCancelDisplayConfiguration',b'_CGCompleteDisplayConfiguration',
                       b'_CGDisplayIsAlwaysInMirrorSet',b'_CGDisplayMirrorsDisplay'):
            assert marker in menu,marker
        for symbol in (b'_CGDisplayHideCursor',b'_CGDisplayShowCursor',b'_CGWarpMouseCursorPosition',
                       b'_CGEventPost',b'_CGConfigureDisplayWithDisplayMode'):
            assert symbol not in menu,symbol
        print('PASS source-specific mirror profiles, legacy keyboard controls, automatic panel source and read-only diagnostics')
        plist=(folder/'System/Library/LaunchDaemons/org.erhai.camera.extension.plist').read_bytes()
        assert b'/opt/erhai/libexec/ErhaiCameraExtension.systemextension/Contents/MacOS/ErhaiCameraExtension' in plist
    print('PASS',kind,'project files',len(actual),'Mach-O identities',signable,'updated files',len(files),
          'unchanged Data and Apple trust layers, KC',sha(kc))

if __name__=='__main__':
    if not __debug__:raise RuntimeError('assertions required')
    os.umask(0o077)
    assert sha(original.read_bytes())==digest
    _,_,rd,tc=gate.payload(original)
    seed,old=packed.split(rd)
    with tempfile.TemporaryDirectory() as t:
        d=Path(t).resolve()
        img=d/'E.img'
        img.write_bytes(unpack(old))
        baseline=extract(img,d/'E')
        for k in ('upstream','combined'):
            inspect(artifacts,k,baseline,seed,gate.modules(tc)[1:],d)
