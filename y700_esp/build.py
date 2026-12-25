#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Add a separate leased ESP to a disposable TurnipMetal 02 + WB staging tree."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess as sp
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
BASE = ROOT/'y700-macos'
sys.path.insert(0, str(ROOT))
from y700_ufs import write_booster as wb

if not __debug__:
    raise RuntimeError('enable assertions')


def once(path, before, after):
    data = path.read_text()
    if data.count(before) != 1:
        raise ValueError(f'Unexpected source in {path.name}: {before}')
    path.write_text(data.replace(before, after))


def stage(tmp):
    ufs = wb.stage(tmp)
    # Only temporary files. Keep the old SD driver and its power hooks.
    sd = tmp/'sdhc.cpp'
    shutil.copyfile(ROOT/'y700_sdhc/sdhc.cpp', sd)
    once(sd, 'void y700_sd_after_join_power(void* ramBlock) {',
         'void y700_publish_esp(void*);\nvoid native_ufs_esp_data_power(int);\nvoid y700_sd_after_join_power(void* ramBlock) {')
    for state, value in (('off', 0), ('on', 1)):
        unlock = f'void y700_sd_unlock_after_{state}(void* mtx) {{\n    lck_mtx_unlock(mtx);'
        once(sd, unlock, unlock + f'\n    native_ufs_esp_data_power({value});')
    once(sd, '        void* thread = nullptr;\n        if (kernel_thread_start(signThreadContinue(sdhcWorkerThread)',
         '        y700_publish_esp(ramBlock);\n        void* thread = nullptr;\n        if (kernel_thread_start(signThreadContinue(sdhcWorkerThread)')
    for name in ('EspLayout.h', 'EspInterface.h', 'EspLease.inc'):
        shutil.copyfile(HERE/name, ufs/name)
    layout = ufs/'RootLayout.h'
    once(layout, 'struct StoreLayout {', 'struct StoreLayout {\n  PartitionRange esp;')
    once(layout, '// Find the Apple APFS partition', '#include "EspLayout.h"\n\n// Find the Apple APFS partition')
    once(layout, '  gRootDiagnostic.first = layout->macos.first;',
         '  layout->esp = y700EspPartition(gScratch, count, last, backup, *layout);\n  gRootDiagnostic.first = layout->macos.first;')
    cmd = ufs/'RootCommands.h'
    once(cmd, 'static PartitionRange gAllowedNvram;', '''static PartitionRange gAllowedNvram;
static PartitionRange gAllowedEsp;
extern "C" int native_ufs_esp_rw_active(void);
static inline bool y700EspWrite(uint64_t lba, uint32_t blocks) {
  return lba >= 6000000 && gAllowedEsp.contains(lba, blocks) && native_ufs_esp_rw_active();
}''')
    once(cmd, '(!store && !gAllowedNvram.contains (lba, blocks))',
         '(!store && !gAllowedNvram.contains (lba, blocks) && !(cdb[1] == 8 && y700EspWrite(lba, blocks)))')
    once(cmd, '(!gAllowedData.contains (lba, blocks) && !gAllowedNvram.contains (lba, blocks))',
         '(!gAllowedData.contains (lba, blocks) && !gAllowedNvram.contains (lba, blocks) && !(fua && y700EspWrite(lba, blocks)))')
    source = ufs/'NativeUfs.cpp'
    once(source, 'static UfsRootDiagnostics gRootDiagnostic;', 'static void espTransportFailure();\nstatic UfsRootDiagnostics gRootDiagnostic;')
    recovery = 'static bool hostRecoverRun (const char *reason)\n{'
    once(source, recovery, recovery+'\n  espTransportFailure();')
    once(source, 'IOReturn NativeUfs::setPowerState', '#include "EspLease.inc"\n\nIOReturn NativeUfs::setPowerState')
    once(source, '  if (!fPowerJoined) return kIOPMAckImplied;', '''  if (!fPowerJoined) return kIOPMAckImplied;
  if (state == sm8750power::kOff && fPowerSeenOn) espSleep();''')
    once(source, '    if (hostResume ()) hostWbPublish ();',
         '    if (hostResume ()) { espWake(); hostWbPublish (); }')
    once(source, '  gAllowedNvram = layout.nvram;', '  gAllowedNvram = layout.nvram;\n  gAllowedEsp = layout.esp;')
    once(source, '  if (gPowerArg) joinPower ();', '  registerEspRwLease();\n  if (gPowerArg) joinPower ();')
    once(source, '  hostWbStop (this);', '  espSleep();\n  hostWbStop (this);')
    once(source, '#include <libkern/crypto/sha2.h>', '')
    assert 'sha2' not in source.read_text().lower()
    return ufs


def models(tmp, ufs):
    sp.run([sys.executable, '-B', HERE/'firmware.py', '--test'], check=True)
    sd = (tmp/'sdhc.cpp').read_text()
    hook = sd[sd.index('void y700_sd_after_join_power('):sd.index('int32_t y700_sd_doEjectMedia(')]
    (tmp/'JoinPower.inc').write_text(hook)
    disk = (HERE/'EspDisk.cpp').read_text()
    transfer = disk[disk.index('  IOReturn doAsyncReadWrite('):disk.index('\n};\nOSDefineMetaClassAndStructors')]
    (tmp/'DiskTransfer.inc').write_text(transfer)
    sp.run(['c++', '-std=c++17', '-O1', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
            '-fno-sanitize-recover=all', '-I', tmp, HERE/'test_disk.cpp', '-o', tmp/'disk-tests'], check=True)
    sp.run([tmp/'disk-tests'], check=True)
    for name, inc, call, modes in (('root_publication', 'test_lease.inc', 'testEsp', [0, 1]),
                                   ('coherent_dma', 'test_command.inc', 'testEspCommands', [1])):
        source = ufs/'tests'/(name+'.cpp')
        once(source, 'int main ()', f'#include "{inc}"\nint main ()')
        first = '  testTabletLayout ();' if name == 'root_publication' else '  testPrepareIssueAndCompleteBarriers ();'
        once(source, first, '  '+call+'();\n'+first)
        for mode in modes:
            sp.run(['c++', '-std=c++17', '-O1', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
                    '-fno-sanitize-recover=all', f'-DNATIVE_UFS_DATA_WRITES={mode}', '-I', ufs, '-I', HERE,
                    '-I', BASE/'drivers/common/smmu', source, '-o', tmp/'esp-tests'], check=True)
            sp.run([tmp/'esp-tests'], check=True)


def compile_objects(tmp, ufs):
    from y700_peripherals.additions import check_calls
    headers = Path(sp.check_output(['xcrun', '--show-sdk-path'], text=True).strip()) / (
        'System/Library/Frameworks/Kernel.framework/Headers')
    compat = tmp/'KernelWait.h'
    compat.write_text('#include <kern/sched_prim.h>\nextern "C" kern_return_t clear_wait(thread_t, wait_result_t);\n')
    args = ['/usr/bin/clang++', '-target', 'arm64e-apple-macosx26.0', '-std=c++17', '-mkernel',
            '-fapple-kext', '-fno-c++-static-destructors', '-O2', '-ffreestanding', '-ffixed-x18',
            '-mno-red-zone', '-fno-jump-tables', '-mgeneral-regs-only', '-fno-exceptions', '-fno-rtti',
            '-fno-builtin', '-fno-stack-protector', '-DKERNEL', '-DKERNEL_PRIVATE', '-DKERNEL_EXTENSION',
            '-DAPPLE', '-D__APPLE_API_PRIVATE', '-D__APPLE_API_UNSTABLE', '-Wno-sign-conversion',
            '-isystem', headers, '-include', ROOT/'y700_dp/KernelTarget.h', '-include', compat, '-I', ufs]
    for path in sorted((BASE/'drivers/common').glob('*/')):
        args.extend(['-I', path])
    for name, source, extra in (
            ('NativeUfs', ufs/'NativeUfs.cpp', ['-DNATIVE_UFS_DATA_WRITES=1', '-DSM8750_KEXT_NAME="NativeUfs"']),
            ('EspDisk', HERE/'EspDisk.cpp', ['-DSM8750_KEXT_NAME="NativeRamBlock"'])):
        obj = tmp/(name+'.o')
        sp.run([*args, *extra, '-c', source, '-o', obj], check=True)
        assert 'arm64e' in sp.check_output(['file', obj], text=True)
        assert b'___chkstk_darwin' not in obj.read_bytes()
        check_calls(obj)
    sd = tmp/'Y700Sdhc.o'
    sp.run(['clang++', '-target', 'arm64e-apple-ios26.0', '-O2', '-ffreestanding',
            '-mbranch-protection=pac-ret+b-key', '-mno-red-zone', '-ffixed-x18', '-fno-jump-tables',
            '-std=c++17', '-fno-exceptions', '-fno-rtti', '-Wall', '-Wextra', '-Werror',
            '-Wno-incompatible-sysroot', '-I',
            ROOT/'y700_sdhc', '-mgeneral-regs-only', '-fno-builtin', '-c', tmp/'sdhc.cpp', '-o', sd], check=True)
    asm = sp.check_output(['llvm-objdump', '-d', sd], text=True)
    assert not any(op in asm for op in ('\tblr\t', '\tbr\t'))
    assert 'pacia\tx16, x17' in asm and '#0xd507' in asm
    print('PASS arm64e NativeUfs + WB, EldenEspDisk and Y700Sdhc')


def verify(kc):
    for item in (b'EldenEspDisk', b'EldenEspFirstLba', b'EldenEspBlocks', b'elden_esp_rw_lease', b'elden_esp_rw_renew',
                 b'Y700GuardValid', b'Y700DiskBytes', b'TB322FC-TM02-v1', b'Y700BootAttempts',
                 b'Y700MacosAttempts', b'Y700Sdhc:', b'UfsWbSummary', b'UfsWbResumeChecks'):
        assert item in kc, item
    assert b'EldenSdhcDisk' not in kc
    print('PASS linked TM02 leased ESP, guard snapshot, TF card and WriteBooster')


def install(w, k):
    from y700_peripherals.energy import abi
    assert w == w.resolve() and w != ROOT.parent/'work' and k.resolve() == w/'native-kexts'
    disk = w/'persistent-kexts/NativeUfs/NativeUfs.o'
    mod = k/'NativeRamBlock'
    sd = mod/'Y700Sdhc.o'
    desc = k/'NativeRamBlock.json'
    listing = mod/'objects.json'
    for path in (disk, sd, desc, listing):
        assert path.resolve() == path and path.is_file() and path.stat().st_nlink == 1
    expected = json.loads(listing.read_text())
    assert expected[-1] == '/build/native-kexts/NativeRamBlock/Y700Sdhc.o'
    assert b'UfsWbSummary' in disk.read_bytes() and b'elden_esp_rw_lease' not in disk.read_bytes()
    config = json.loads(desc.read_text())
    vt = config['vtable']
    assert vt['class'] == 'NativeRamBlock' and vt['base'] == 'IOBlockStorageDevice'
    config['vtable'] = [vt, dict(vt, **{'class': 'EldenEspDisk'})]
    assert not (mod/'EspDisk.o').exists()
    with tempfile.TemporaryDirectory(dir=w) as folder:
        tmp = Path(folder)
        compile_objects(tmp, stage(tmp))
        old, old_auth = abi(disk)
        new, new_auth = abi(tmp/'NativeUfs.o')
        assert new == old | {'_native_ufs_esp_'+f for f in ('read','write','sync','info','rw_active','set_notify','data_power')}, old ^ new
        assert not old_auth - new_auth, old_auth - new_auth
        assert abi(sd) == abi(tmp/'Y700Sdhc.o')
        (tmp/'NativeUfs.o').replace(disk)
        (tmp/'EspDisk.o').replace(mod/'EspDisk.o')
        (tmp/'Y700Sdhc.o').replace(sd)
        listing.write_text(json.dumps(expected + ['/build/native-kexts/NativeRamBlock/EspDisk.o']))
        desc.write_text(json.dumps(config))
        print('PASS staged ESP with original SDHC ABI and', len(new), 'UFS exports')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--kernel', action='store_true')
    options = parser.parse_args()
    with tempfile.TemporaryDirectory() as folder:
        tmp = Path(folder).resolve()
        ufs = stage(tmp)
        models(tmp, ufs)
        if options.kernel:
            compile_objects(tmp, ufs)
