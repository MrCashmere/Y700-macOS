# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Host build helpers on text and in-memory fixtures. No installer entry point is invoked."""
import ast
from hashlib import sha256
import io
import os
from pathlib import Path
import platform
import runpy
import shutil
import stat
import struct
import subprocess as sp
import sys
import tempfile
import tomllib
import unittest
import zlib
from unittest.mock import MagicMock, patch

REPO = Path(__file__).resolve().parents[1]/'y700-macos'


sys.path.insert(0, str(REPO/'image'))


class Requirements(unittest.TestCase):
    def test_esp_and_persistent_data_travel_together(self):
        main = runpy.run_path(str(REPO/'tools/build'))['main']
        with tempfile.TemporaryDirectory() as folder:
            def parse(target, *opts):
                args = ['tools/build', target, '--output', folder, '--inputs', folder, *opts]
                cache = {'prune': MagicMock(), 'resolve': MagicMock()}
                dispatch = MagicMock()
                with patch.object(sys, 'platform', 'linux'), patch.object(sys, 'argv', args), \
                        patch.dict(main.__globals__, _dispatch=dispatch, product_cache_tools=lambda: cache), \
                        patch.object(sys, 'stderr', io.StringIO()) as errors:
                    try:
                        main()
                    except SystemExit as error:
                        self.assertEqual(error.code, 2)
                        dispatch.assert_not_called()
                        cache['prune'].assert_not_called()
                        return errors.getvalue()
                    dispatch.assert_called_once()
                    self.assertEqual(dispatch.call_args.args[0].target, target)
                    cache['prune'].assert_called_once()
                    return ''

            for target, options in [('desktop', []), ('boot', ['--data-seed', 'seed', '--trust-cache', 'cache'])]:
                with self.subTest(target=target):
                    self.assertIn('--esp', parse(target, *options, '--persistent-data'))
                    self.assertIn('--persistent-data', parse(target, *options, '--esp'))
                    self.assertEqual(parse(target, *options, '--persistent-data', '--esp'), '')
            self.assertEqual(parse('boot'), '')
            self.assertIn('together', parse('boot', '--data-seed', 'seed', '--persistent-data', '--esp'))

    def test_namespace_preflight(self):
        build = runpy.run_path(str(REPO/'tools/build-support/volumes.py'))['build']
        failures = {'absent': 'unshare not found .*util-linux', 'refused': r'unshare -r failed \(permission denied\)',
                    'stdout only': r'unshare -r failed \(disabled\)', 'silent': r'unshare -r failed \(exit 2\)',
                    'cannot start': 'unshare -r cannot start .*not executable'}
        for prebuilt in (False, True):
            for case in ('available', *failures, 'darwin'):
                with self.subTest(case=case, prebuilt=prebuilt), tempfile.TemporaryDirectory() as tmp:
                    root = Path(tmp)
                    events = []
                    guest = MagicMock(return_value=root)
                    verify = MagicMock()
                    stage = MagicMock()

                    def command(args, **kw):
                        if args == ['unshare', '-r', 'true']:
                            self.assertEqual(kw, dict(capture_output=True, text=True))
                            events.append('probe')
                            if case == 'cannot start':
                                raise OSError('not executable')
                            if case in ('stdout only', 'silent'):
                                return sp.CompletedProcess(args, 2, 'disabled' if case == 'stdout only' else '', '')
                            if case == 'refused':
                                return sp.CompletedProcess(args, 1, '', 'unshare:\npermission denied\n')
                            return sp.CompletedProcess(args, 0, '', '')
                        self.assertNotIn(case, failures, 'reached Apple inputs before checking unshare')
                        self.assertTrue(kw['check'])
                        if args[:3] == [sys.executable, REPO/'tools/fetch-inputs.py', 'fetch']:
                            events.append('fetch')
                            return sp.CompletedProcess(args, 0)
                        self.assertEqual(args[:3], [sys.executable, REPO/'image/build_volumes.py', 'Disk'])
                        events.append('Disk')
                        raise sp.CalledProcessError(1, args)

                    which = MagicMock(return_value=None if case == 'absent' else '/fixture/unshare')
                    with patch.object(sys, 'platform', 'darwin' if case == 'darwin' else 'linux'), \
                            patch.dict(os.environ, APFS_PREBUILT_DIR=tmp if prebuilt else '', ERHAI_PRODUCT_CACHE=tmp), \
                            patch.object(shutil, 'which', which), patch.object(sp, 'run', command), \
                            patch.dict(build.__globals__, prepare_guest=guest, verify_apple_file=verify, stage_encrypted=stage):
                        if case not in failures:
                            # A successful probe must still propagate failure of the actual Disk command.
                            with self.assertRaises(sp.CalledProcessError):
                                build(root, root, None, 65536)
                            self.assertEqual(events, ([] if case == 'darwin' else ['probe']) + ['fetch']*3 + ['Disk'])
                            self.assertEqual(verify.call_count, 3)
                            self.assertEqual(guest.call_args.kwargs['need_headers'], not prebuilt)
                        else:
                            with self.assertRaisesRegex(SystemExit, failures[case]):
                                build(root, root, None, 65536)
                            self.assertEqual(events, [] if case == 'absent' else ['probe'])
                            self.assertFalse((root/'volumes/apple.lock.toml').exists())
                            stage.assert_not_called()
                            verify.assert_not_called()
                            guest.assert_not_called()
                    if case == 'darwin':
                        which.assert_not_called()
                    else:
                        which.assert_called_once_with('unshare')

    def test_bundle_disk_reuse_without_user_namespaces(self):
        main = runpy.run_path(str(REPO/'tools/build'))['main']
        preflight = runpy.run_path(str(REPO/'tools/build-support/preflight.py'))
        volumes = runpy.run_path(str(REPO/'tools/build-support/volumes.py'))['build']
        size = runpy.run_path(str(REPO/'tools/installer/layout.py'))['disk_capacity_mib']('macos')
        real_load, real_stat = runpy.run_path, Path.stat
        rejected = {'missing cpio': 'cpio not found', 'missing inputs': 'download Xcode', 'darwin': 'x86_64 Linux'}
        for update in (False, True):
            for case in ('local', 'restored', 'miss', 'incomplete', 'wrong size', *rejected):
                with self.subTest(update=update, case=case), tempfile.TemporaryDirectory() as tmp:
                    root = Path(tmp).resolve()
                    work = root/'desktop/volumes'
                    mode = ['--from-source'] if case == 'missing inputs' else ['--prebuilt', 'auto']
                    args = ['tools/build', 'bundle', '--inputs', tmp, '--output', tmp, '--layout', 'macos',
                            *mode, *(['--update-only'] if update else [])]
                    events = []
                    files = {'disk.img', 'scratch-disk.img'} if case == 'incomplete' else set()
                    if case in ('local', 'wrong size'):
                        files = {'disk.img', 'disk.json', 'scratch-disk.img'}

                    def file_stat(path, **kw):
                        if path.parent == work and path.name in files:
                            return MagicMock(st_mode=stat.S_IFREG, st_size=(size << 20) - (case == 'wrong size'))
                        return real_stat(path, **kw)

                    def unlink(path, *, missing_ok):
                        self.assertEqual(path.parent, work)
                        files.remove(path.name)

                    def restore(cache, category, key, items, **kw):
                        self.assertTrue(kw['private'])
                        events.append(category)
                        if category == 'disk':
                            return {} if case == 'restored' else None
                        self.assertEqual(category, 'apple-trustcache')
                        return {}

                    def load(path):
                        if Path(path).name == 'preflight.py':
                            return preflight
                        if Path(path).name == 'prebuilt.py':
                            return {'hydrate': lambda *_: root}
                        if Path(path).name == 'product_cache.py':
                            return {'resolve': lambda _: root, 'restore_tree': restore, 'prune': lambda _: None}
                        return real_load(path)

                    def which(name):
                        if name == 'unshare':
                            events.append('lookup')
                            if case == 'restored':
                                return None
                        return None if name == 'cpio' and case == 'missing cpio' else '/fixture/'+name

                    def command(args, **kw):
                        if args == ['tar', '--version'] or args[:2] == ['cc', '-E']:
                            return sp.CompletedProcess(args, 0, 'GNU tar', '')
                        self.assertEqual(args, ['unshare', '-r', 'true'])
                        events.append('probe')
                        return sp.CompletedProcess(args, 1, '', 'permission denied')

                    def step(python, tool, target, *args, env):
                        if tool == REPO/'tools/installer-build' or target == 'kernel':
                            return
                        self.assertEqual(target, 'desktop')
                        events.append(target)
                        with patch.object(Path, 'unlink', unlink), patch.dict(os.environ, APFS_PREBUILT_DIR=env['APFS_PREBUILT_DIR']):
                            volumes(root/'desktop', root, None, size, digests={'Data': 'data'}, root_identity='root')
                        raise StopIteration  # Stop before any packaging.

                    host = 'darwin' if case == 'darwin' else 'linux'
                    hit = case in ('local', 'restored')
                    with patch.object(sys, 'platform', host), patch.object(sys, 'argv', args), \
                            patch.object(platform, 'machine', return_value='x86_64'), patch.object(os, 'access', return_value=True), \
                            patch.object(shutil, 'which', which), patch.object(sp, 'run', command), \
                            patch.object(runpy, 'run_path', load), patch.dict(main.__globals__, run=step), \
                            patch.object(Path, 'stat', file_stat), patch.object(sys, 'stdout', io.StringIO()), \
                            patch.object(sys, 'stderr', io.StringIO()) as errors, \
                            patch.dict(preflight['check'].__globals__, library=lambda _: True, static_busybox=lambda: True,
                                       apple_members=lambda *_: [], docker_problems=lambda _: [], free_gib=lambda _: (1000, tmp)), \
                            self.assertRaises(StopIteration if hit else SystemExit) as stopped:
                        main()
                    if case in rejected:
                        self.assertIn(rejected[case], errors.getvalue())
                        self.assertEqual(events, [])
                    elif hit:
                        self.assertEqual(events, ['desktop'] + (['disk'] if case == 'restored' else []) + ['apple-trustcache'])
                    else:
                        self.assertRegex(str(stopped.exception), 'unshare -r failed .*permission denied')
                        self.assertEqual(events, ['desktop', 'disk', 'lookup', 'probe'])
                        self.assertFalse((work/'apple.lock.toml').exists())


class FileIdentity(unittest.TestCase):
    def test_same_file_and_aliases(self):
        script = REPO/'tools/installer-pack'
        module = runpy.run_path(str(script))
        outer, = [n for n in ast.parse(script.read_text()).body if isinstance(n, ast.FunctionDef) and n.name == 'main']
        add, = [n for n in outer.body if isinstance(n, ast.FunctionDef) and n.name == 'add']
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder).resolve()
            directory = root/'out'
            directory.mkdir()
            alias = root/'alias'
            alias.symlink_to(directory, target_is_directory=True)
            target = directory/'input.txt'
            source = root/'source.txt'
            source.write_bytes(b'source')
            files = {}
            module.update(out=alias.resolve(), names={'sample': target.name}, files=files)
            exec(compile(ast.Module([add], []), str(script), 'exec'), module)
            hardlink = root/'hardlink'
            with patch.object(shutil, 'copyfile', wraps=shutil.copyfile) as copy:
                for path, expected in ((source, 1), (target, 0), (alias/target.name, 0), (hardlink, 0), (source, 1)):
                    with self.subTest(path=str(path), copies=expected):
                        if path == hardlink:
                            hardlink.hardlink_to(target)
                        if path == source and target.exists():
                            source.write_bytes(b'other source')
                        copy.reset_mock()
                        files.clear()
                        module['add']('sample', path)
                        self.assertEqual(copy.call_count, expected)
                        self.assertEqual(target.read_bytes(), path.read_bytes())
                        self.assertEqual(files, {'sample': dict(name='input.txt', bytes=target.stat().st_size,
                                                                sha256=sha256(target.read_bytes()).hexdigest())})
                with self.assertRaises(FileNotFoundError):
                    module['add']('sample', root/'missing')
                link = directory/'indirect'
                link.symlink_to(source)
                (root/'indirect').write_bytes(b'candidate')
                with self.assertRaises(ValueError):
                    module['add']('indirect', root/'indirect')
                self.assertEqual(source.read_bytes(), b'other source')


class DiskWriter(unittest.TestCase):
    logical = 64 << 30
    main = (1025 << 20, (64 << 30) - (1026 << 20))

    def test_exact_fit_counts_the_header_before_the_bitmap(self):
        import system_disk as disk
        page, mib, gib = disk.PAGE, 1 << 20, 1 << 30
        # Reference geometry from the existing host wrapper: each whole MiB
        # must fit beside its OWN bitmap and a single 4 KiB header.
        def required(n):
            return (1 + (n+32767)//32768 + n)*4096
        for size in (64*gib, 65*gib, 96*gib, 128*gib, 256*gib):
            pages = size//page
            for delta in (-page, -1, 0, 1, page, mib-1, mib, mib+page):
                with self.subTest(size=size, delta=delta):
                    physical = required(pages) + delta
                    logical = disk.store_pages(physical)
                    self.assertEqual(logical % (mib//page), 0)
                    self.assertLessEqual(required(logical), physical)
                    self.assertGreater(required(logical + mib//page), physical)
                    self.assertEqual(logical, pages + (mib//page if delta == mib+page else
                                                       -mib//page if delta < 0 else 0))
        for size in (-1, 0, 1, page-1, page, 2*page):
            self.assertEqual(disk.store_pages(size), 0)
        # A 64 GiB partition still cannot hold a 64 GiB logical disk.
        for capacity in (64*gib, required(64*gib//page)-1):
            with self.assertRaisesRegex(ValueError, 'at least 64 GiB'):
                disk.geometry(disk.store_pages(capacity)*page)
        self.assertEqual(disk.geometry(disk.store_pages(required(64*gib//page))*page)[1], self.main)

    def test_layout_and_reader_agree_before_reusing_an_existing_store(self):
        import system_disk as disk
        layout = runpy.run_path(str(REPO/'tools/installer/layout.py'))
        build = runpy.run_path(str(REPO/'tools/build'))
        # Synthetic sector counts in the legacy wrapper, not FC disk sizes.
        for sectors, gib in ((60768774, 64), (69157638, 96)):
            settings = dict(model='opd2413', disk_sectors=sectors, android_gib=153)
            physical = layout['macos_bytes']('android-macos', **settings)
            logical = build['disk_capacity']('android-macos', **settings)
            self.assertEqual(logical, gib*1024)
            pages = logical * 256
            first = 1 + disk.bitmap_blocks(pages)
            self.assertEqual(physical, (first+pages)*disk.PAGE)
            # Reserve 24 GiB for downloads after the header, bitmap and
            # at most 40 GiB of workspace. Never shrink the logical minimum.
            self.assertGreaterEqual(physical - first*disk.PAGE - (40 << 30), 24 << 30)
            if gib > 64:
                header = disk.store_header(pages-256, 0)
                read = MagicMock(return_value={0: header})
                with self.assertRaisesRegex(ValueError, 'installed system disk has'):
                    disk.Store(read, pages)
                read.assert_called_once_with([0])

    def test_fc_store_budget_is_unchanged(self):
        import storage
        rows = storage.matrix({})
        self.assertEqual(len(rows), 6)
        self.assertEqual({(r['ram_gb'], r['storage_gb']) for r in rows},
                         {(ram, gb) for ram in (12, 16) for gb in (256, 512, 1024)})
        for r in rows:
            self.assertEqual(r['macos_blocks'], 50958101)
            self.assertGreaterEqual(r['unassigned_userdata_blocks'], 16 * storage.GIB)
            self.assertFalse(r['hardware_tested'])

    def capture(self, size, *, refused=False):
        # The production seek/write loop runs on a sparse in-memory recorder.
        # No real volume commands or disk image creation.
        import system_disk
        handle = MagicMock()
        handle.__enter__.return_value = handle
        writes = {}
        at = None

        def seek(offset):
            nonlocal at
            self.assertGreaterEqual(offset, 0)
            at = offset

        def write(data):
            self.assertNotIn(at, writes)
            self.assertLessEqual(at+len(data), self.logical if size is None else self.main[0]+size)
            writes[at] = bytes(data)
            return len(data)

        handle.seek.side_effect = seek
        handle.write.side_effect = write
        tools = MagicMock(ROLES={'D': 1, 'B': 2, 'V': 3})
        with tempfile.TemporaryDirectory() as temp, patch.object(system_disk, 'volume_tools', return_value=tools), \
                patch.object(system_disk, 'isc_container'), patch.object(system_disk, 'copy_into'), \
                patch.object(system_disk, 'volumes', return_value={}), patch.object(system_disk, 'open', create=True, return_value=handle) as opening:
            disk = Path(temp)/'mock'
            args = (None, disk, self.logical, {'Data': 'd', 'Preboot': 'p', 'VM': 'v'}, 'mkapfs')
            if refused:
                with self.assertRaises(ValueError):
                    system_disk.assemble(*args, container=size)
                opening.assert_not_called()
                return
            system_disk.assemble(*args, container=size)
            handle.truncate.assert_called_once_with(self.logical)
            length = self.main[1] if size is None else size
            tools.Image.assert_called_once_with(disk, self.main[0], length)
            self.assertEqual(tools.add_volumes.call_args.kwargs['grow_to'], length)
            self.assertFalse(disk.exists())
        return writes

    def test_reciprocal_tables(self):
        writes = self.capture(None)
        sectors = self.logical // 512
        self.assertEqual(sorted(writes), [0, 512, 1024, (sectors-33)*512, self.logical-512])
        self.assertEqual(writes[0][510:], b'\x55\xaa')
        for current, backup, table in ((1, sectors-1, 2), (sectors-1, 1, sectors-33)):
            header = bytearray(writes[current*512])
            self.assertEqual(len(header), 512)
            self.assertEqual(header[:8], b'EFI PART')
            size, crc = struct.unpack_from('<II', header, 12)
            self.assertEqual(size, 92)
            struct.pack_into('<I', header, 16, 0)
            self.assertEqual(zlib.crc32(header[:size]), crc)
            self.assertEqual(struct.unpack_from('<QQ', header, 24), (current, backup))
            address, count, item, table_crc = struct.unpack_from('<QIII', header, 72)
            self.assertEqual((address, count, item), (table, 128, 128))
            self.assertEqual(len(writes[table*512]), count*item)
            self.assertEqual(zlib.crc32(writes[table*512]), table_crc)
        self.assertEqual(writes[1024], writes[(sectors-33)*512])

    def test_staging_does_not_write_the_backup(self):
        whole = self.capture(None)
        chunk = 128 << 20
        grown = ((40 << 30) - self.main[0]) // chunk * chunk
        for size in (grown, self.main[1]):
            with self.subTest(size=size):
                self.assertEqual(self.capture(size), {offset: whole[offset] for offset in (0, 512, 1024)})
        for size in (0, -1, self.main[1]+1):
            with self.subTest(size=size):
                self.capture(size, refused=True)

    def test_cache_tracks_writer_even_with_fixed_root_identity(self):
        tools = tomllib.loads((REPO/'pins/image-tools.lock.toml').read_text())
        with tempfile.TemporaryDirectory() as temp:
            copy = Path(temp)
            paths = ['boards/erhai/board.toml', 'tools/build-support/volumes.py',
                     'image/apfs_vm.py', 'image/packed_ramdisk.py', 'image/build_volumes.py',
                     'image/system_disk.py', 'image/data-template.sh', 'image/seed_settings.py', 'image/apple_trust.py']
            paths.extend('image/'+p for kind in ('apfsprogs', 'linux-apfs-rw') for p in tools[kind]['patches'])
            for rel in paths:
                (copy/rel).parent.mkdir(parents=True, exist_ok=True)
                shutil.copyfile(REPO/rel, copy/rel)
            mod = runpy.run_path(str(copy/'tools/build-support/volumes.py'))

            def keys():
                return (mod['disk_cache_key']('fixed', 'data', 65536, tools),
                        mod['project_cache_key']('project', tools), mod['apple_trustcache_key']('v', ['a', 'b']))

            before = keys()
            with (copy/'image/system_disk.py').open('a') as out:
                out.write('\n# revised GPT assembly\n')
            after = keys()
            self.assertNotEqual(before[0], after[0])
            self.assertEqual(before[1:], after[1:])

    def test_no_new_receipt_for_an_interrupted_disk(self):
        # Exercise only the wrapper's volume-reuse block. Never hydrate or build anything.
        src = (REPO.parent/'build_y700_macos.py').read_text()
        code = src[src.index('# Keep kernelcollection-persistent.bin'):src.index('# 5. Run tools/build desktop')]
        desktop = runpy.run_path(str(REPO/'tools/build-support/desktop.py'))
        import root_inputs
        with tempfile.TemporaryDirectory() as temp:
            out = Path(temp)
            folder = out/'desktop/volumes'
            folder.mkdir(parents=True)
            for name in ('disk.img', 'disk.json', 'scratch-disk.img'):
                (folder/name).write_bytes(b'incomplete')
            (folder.parent/'desktop.toml').write_text('')
            with patch.object(runpy, 'run_path', return_value={'_recipe_volume_digests': lambda _: {'Data': 'fresh'}}), \
                    patch.object(root_inputs, 'record') as record, patch.object(root_inputs, 'identity', return_value='fresh'):
                exec(code, dict(OUTPUT=out, REPO=REPO, runpy=runpy, sys=sys))
                record.assert_not_called()
            self.assertFalse((folder.parent/'data-recipe.sha256').exists())
            desktop['drop_stale'](folder.parent, {'Data': 'fresh', 'Project': 'fresh'}, 'fresh')
            self.assertFalse(any(folder.iterdir()))


if __name__ == '__main__':
    unittest.main()
