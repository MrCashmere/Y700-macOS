# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Host build helpers on text and in-memory fixtures. No installer entry point is invoked."""
import ast
from hashlib import sha256
import io
from itertools import product
import json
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
from types import SimpleNamespace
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
        import root_inputs
        import system_disk
        main = runpy.run_path(str(REPO/'tools/build'))['main']
        support = REPO/'tools/build-support'
        preflight = runpy.run_path(str(support/'preflight.py'))
        volumes = runpy.run_path(str(support/'volumes.py'))
        pc = runpy.run_path(str(support/'product_cache.py'))
        desktop = runpy.run_path(str(support/'desktop.py'))
        layout = runpy.run_path(str(REPO/'tools/installer/layout.py'))
        size = layout['disk_capacity_mib']('macos')
        tools = tomllib.loads((REPO/'pins/image-tools.lock.toml').read_text())
        pin = main.__globals__['PIN']
        data = sha256(b'data').hexdigest()
        identity = root_inputs.identity(False)
        in_system = root_inputs.identity(True)
        key = volumes['disk_cache_key'](identity, data, size, tools)
        other = volumes['disk_cache_key'](identity, sha256(b'other').hexdigest(), size, tools)
        real_stat, real_unlink, real_iterdir = Path.stat, Path.unlink, Path.iterdir
        rejected = {'missing cpio': 'cpio not found', 'missing inputs': 'download Xcode', 'darwin': 'x86_64 Linux'}
        local = ('local', 'incomplete', 'wrong size', 'no data stamp', 'bad data stamp', 'no root stamp',
                 'bad json', 'no root key', 'changed root', 'cryptex', 'local cryptex', 'changed data')
        unrelated = ('deep marker', 'invalid path', 'invalid file record')
        cached = ('restored', 'override', 'stale with cache', 'other key', 'no marker', 'partial cache',
                  'bad marker', 'non-object', 'null metadata', 'wrong cached size', 'wrong root', 'lookup only', *unrelated)
        for update, preview, prebuilt in product((False, True), repeat=3):
            cases = ('miss', 'missing unshare')
            cases += local + cached + ('missing cpio', 'darwin') if prebuilt else (
                'local', 'restored', 'other key', 'override', 'missing inputs')
            # Even a successful early probe cannot authorize creation in the desktop process.
            samples = [(case, False) for case in cases] + [('miss', True), ('incomplete', True), ('wrong size', True)]
            for case, early_ok in samples:
                with self.subTest(update=update, preview=preview, prebuilt=prebuilt, case=case, early_ok=early_ok), \
                        tempfile.TemporaryDirectory() as tmp:
                    root = Path(tmp).resolve()
                    inputs = root/'inputs'
                    work = root/'desktop/volumes'
                    override = root/'shared' if case in ('override', 'wrong root') else None
                    cache = override or inputs/'products'
                    mode = ['--prebuilt', 'auto'] if prebuilt else ['--from-source']
                    args = ['tools/build', 'bundle', '--inputs', str(inputs), '--output', tmp, '--layout', 'macos',
                            *mode, *(['--update-only'] if update else []), *(['--dry-run'] if preview else []),
                            *(['--cryptex-in-system'] if case in ('cryptex', 'local cryptex') else [])]
                    events = []
                    sdk = {inputs/pin[k]['directory']/'SDKSettings.json': pin[k]['settings_sha256'] for k in ('mac_sdk', 'sdk')}
                    sdk[inputs/pin['kdk']['filename']] = pin['kdk']['sha256']
                    files = {} if case == 'missing inputs' else dict.fromkeys(sdk, 1)

                    def disk(folder, offset=0):
                        folder.mkdir(parents=True, exist_ok=True)
                        sizes = {'disk.img': (size << 20) + offset, 'disk.json': 2, 'scratch-disk.img': 32}
                        files.update({folder/name: length for name, length in sizes.items()})
                        return {name: dict(type='file', size=length) for name, length in sizes.items()}

                    if case in local or case == 'stale with cache':
                        disk(work, int(case == 'wrong size'))
                        if case == 'incomplete':
                            del files[work/'disk.json']
                        if case not in ('no data stamp', 'stale with cache'):
                            receipt = {'bad data stamp': data + '\n', 'changed data': other}.get(case, data)
                            (work.parent/'data-recipe.sha256').write_text(receipt)
                        if case != 'no root stamp':
                            stamp = {'changed root': other, 'local cryptex': in_system}.get(case, identity)
                            record = {} if case == 'no root key' else {'root_inputs_sha256': stamp}
                            (work/root_inputs.STAMP).write_text('{' if case == 'bad json' else json.dumps(record))
                    if case in cached:
                        category = (inputs/'products' if case == 'wrong root' else cache)/'disk'
                        candidates = [other, key] if case in ('override', *unrelated) else [other if case == 'other key' else key]
                        for candidate in candidates:
                            entry = category/candidate
                            offset = int(case == 'wrong cached size' or (case == 'override' and candidate == other))
                            manifest = dict(format=pc['CACHE_FORMAT'], category='disk', key=candidate, metadata={},
                                            files=disk(entry, offset))
                            if case == 'partial cache':
                                del files[entry/'scratch-disk.img']
                            if case != 'no marker':
                                if case == 'null metadata':
                                    manifest['metadata'] = None
                                raw = {'bad marker': '{', 'non-object': '[]'}.get(case, json.dumps(manifest))
                                if case in unrelated and candidate == other:
                                    # An unselected entry must not block the subsequent valid hit.
                                    if case == 'deep marker':
                                        depth = 10000  # Exceeds the host C JSON decoder's nesting limit.
                                        raw = '[' * depth + ']' * depth
                                    else:
                                        manifest['files']['bad\0name' if case == 'invalid path' else 'bad'] = (
                                            {'type': 'file', 'size': 1} if case == 'invalid path' else None)
                                        raw = json.dumps(manifest)
                                (entry/'.complete').write_text(raw)

                    def list_entries(path):
                        if case == 'lookup only' and path == cache/'disk':
                            raise PermissionError('can look up a known key but cannot list the directory')
                        if case in unrelated and path == cache/'disk':
                            return iter([path/other, path/key])
                        return real_iterdir(path)

                    def file_stat(path, **kw):
                        if path in files:
                            return SimpleNamespace(st_mode=stat.S_IFREG, st_size=files[path])
                        return real_stat(path, **kw)

                    def unlink(path, *, missing_ok):
                        self.assertEqual(path.parent, work)
                        if path in files:
                            del files[path]
                        else:
                            real_unlink(path, missing_ok=missing_ok)

                    def place(src, dst, **kw):
                        self.assertEqual(src, cache/'disk'/key/dst.name)
                        self.assertEqual(dst.parent, work)
                        files[dst] = files[src]

                    def restore(folder, category, digest, items, **kw):
                        self.assertEqual(folder, cache)
                        self.assertTrue(kw['private'])
                        events.append(category)
                        if category == 'disk':
                            self.assertEqual(digest, key)
                            with patch.dict(pc['restore_tree'].__globals__, _place_file=place, _touch=lambda _: None):
                                return pc['restore_tree'](folder, category, digest, items, **kw)
                        self.assertEqual(category, 'apple-trustcache')
                        return {}

                    modules = {
                        REPO/'tools/installer/layout.py': layout, REPO/'image/system_disk.py': vars(system_disk),
                        REPO/'image/root_inputs.py': vars(root_inputs), support/'preflight.py': preflight,
                        support/'volumes.py': volumes, support/'prebuilt.py': {'hydrate': lambda *_: events.append('hydrate') or root},
                        support/'product_cache.py': dict(pc, restore_tree=restore, prune=lambda _: self.assertFalse(preview)),
                    }

                    def which(name):
                        if name == 'unshare':
                            events.append('lookup')
                            if case in ('restored', 'override', 'missing unshare', *unrelated):
                                return None
                        return None if name == 'cpio' and case == 'missing cpio' else '/fixture/'+name

                    def command(args, **kw):
                        if args == ['tar', '--version'] or args[:2] == ['cc', '-E']:
                            return sp.CompletedProcess(args, 0, 'GNU tar', '')
                        self.assertEqual(args, ['unshare', '-r', 'true'])
                        events.append('probe')
                        if early_ok and events.count('probe') == 1:
                            return sp.CompletedProcess(args, 0, '', '')
                        return sp.CompletedProcess(args, 1, '', 'permission denied')

                    def step(python, tool, target, *args, env):
                        self.assertTrue(deferred or early_ok, 'started building before cold disk check')
                        if early_ok:
                            self.assertIn('probe', events)
                        if tool == REPO/'tools/installer-build' or target == 'kernel':
                            events.append('installer' if tool == REPO/'tools/installer-build' else 'kernel')
                            return
                        self.assertEqual(target, 'desktop')
                        events.append(target)
                        expected = in_system if '--cryptex-in-system' in args else identity
                        with patch.object(Path, 'unlink', unlink), \
                                patch.dict(os.environ, APFS_PREBUILT_DIR=env.get('APFS_PREBUILT_DIR', '')):
                            desktop['drop_stale'](work.parent, {'Data': data, 'Project': data}, expected)
                            volumes['build'](work.parent, inputs, None, size, digests={'Data': data}, root_identity=expected)
                        raise StopIteration  # Stop before any packaging.

                    host = 'darwin' if case == 'darwin' else 'linux'
                    hit = case in ('local', 'local cryptex', 'restored', 'override', 'stale with cache', 'lookup only', *unrelated)
                    deferred = hit or case in ('other key', 'changed data')
                    before = {p: p.stat().st_mtime_ns for p in root.rglob('*')}
                    with patch.object(sys, 'platform', host), patch.object(sys, 'argv', args), \
                            patch.object(platform, 'machine', return_value='x86_64'), patch.object(os, 'access', return_value=True), \
                            patch.object(shutil, 'which', which), patch.object(sp, 'run', command), \
                            patch.object(runpy, 'run_path', lambda p: modules[Path(p)]), \
                            patch.dict(main.__globals__, run=step, digest=sdk.__getitem__), \
                            patch.dict(os.environ, ERHAI_PRODUCT_CACHE=str(override or '')), \
                            patch.object(Path, 'stat', file_stat), patch.object(Path, 'iterdir', list_entries), \
                            patch.object(sys, 'stdout', io.StringIO()) as out, \
                            patch.object(sys, 'stderr', io.StringIO()) as errors, \
                            patch.dict(preflight['check'].__globals__, library=lambda _: True, static_busybox=lambda: True,
                                       apple_members=lambda *_: [], docker_problems=lambda _: [], free_gib=lambda _: (1000, tmp)):
                        if preview and (deferred or early_ok):
                            main()
                        else:
                            with self.assertRaises(StopIteration if hit else SystemExit) as stopped:
                                main()
                    probe = ['lookup', 'probe']
                    steps = (['hydrate'] if prebuilt else []) + ['kernel', 'installer', 'desktop']
                    if preview or not (deferred or early_ok):
                        self.assertEqual(before, {p: p.stat().st_mtime_ns for p in root.rglob('*')})
                    if case in rejected:
                        self.assertIn(rejected[case], errors.getvalue())
                        self.assertEqual(events, [])
                    elif not (deferred or early_ok):
                        missing = case == 'missing unshare'
                        self.assertIn('unshare not found' if missing else 'unshare -r failed (permission denied)', errors.getvalue())
                        self.assertEqual(events, ['lookup'] if missing else probe)
                        self.assertFalse(out.getvalue())
                    else:
                        self.assertIn(f'System disk {size} MiB', out.getvalue())
                        self.assertNotRegex(out.getvalue(), r'[Ss]ystem disk.*(?:reused|rebuilt)')
                        if deferred:
                            self.assertIn('reuse unconfirmed', out.getvalue())
                            self.assertIn('unshare -r check deferred', out.getvalue())
                        else:
                            self.assertIn('no matching disk found, unshare -r is available', out.getvalue())
                        if preview:
                            self.assertEqual(events, [] if deferred else probe)
                        elif hit:
                            self.assertEqual(events, steps + (['disk'] if case in cached else []) + ['apple-trustcache'])
                        else:
                            self.assertRegex(str(stopped.exception), 'unshare -r failed .*permission denied')
                            self.assertEqual(events, ([] if deferred else probe) + steps + ['disk'] + probe)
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


class SourceRoutingTests(unittest.TestCase):
    @staticmethod
    def cli(*args):
        return sp.run([sys.executable, '-B', REPO.parent/'y700_turnipmetal/lab.py', *args],
                      cwd=REPO.parent, capture_output=True, text=True, timeout=20)

    def test_source_help_default(self):
        implicit = self.cli('--help')
        explicit = self.cli('--tm130', '--help')
        self.assertEqual(implicit.returncode, 0, implicit.stderr)
        self.assertEqual(explicit.returncode, 0, explicit.stderr)
        self.assertEqual(implicit.stdout, explicit.stdout)
        self.assertIn('main 1.3.0 source-only validation', implicit.stdout)
        self.assertIn('--system SYSTEM', implicit.stdout)
        historical = self.cli('--tm100', '--help')
        self.assertEqual(historical.returncode, 0, historical.stderr)
        self.assertIn('source-only 1.0 FC GPU candidate', historical.stdout)
        self.assertNotEqual(implicit.stdout, historical.stdout)

    def test_bare_command_shows_only_source_help(self):
        bare = self.cli()
        explicit = self.cli('--tm130', '--help')
        self.assertEqual(bare.returncode, 0, bare.stderr)
        self.assertEqual(bare.stdout, explicit.stdout)
        self.assertEqual(bare.stderr, '')

    def test_missing_public_source_argument(self):
        implicit = self.cli('stage', '--system')
        explicit = self.cli('--tm130', 'stage', '--system')
        self.assertEqual(implicit.returncode, 2)
        self.assertEqual(explicit.returncode, 2)
        self.assertEqual(implicit.stderr, explicit.stderr)
        self.assertIn('argument --system: expected one argument', implicit.stderr)
        missing_pair = self.cli('stage', '--system', 'not-provided')
        self.assertEqual(missing_pair.returncode, 2)
        self.assertIn('required: --graphics', missing_pair.stderr)
        legacy = self.cli('--tm100', '--system', 'not-provided')
        self.assertEqual(legacy.returncode, 2)
        self.assertIn('required: --turnipmetal', legacy.stderr)

    def test_source_action_never_dispatches_old_boot_parser(self):
        for module in ('bluetooth', 'virt', 'hidpi', 'frame-profile'):
            with self.subTest(module=module):
                implicit = self.cli(module, '--help')
                explicit = self.cli('--tm120', module, '--help')
                self.assertEqual(implicit.returncode, 0, implicit.stderr)
                self.assertEqual(implicit.stdout, explicit.stdout)
        for args in (('--tm120', '--boot', 'forbidden'), ('--tm130', '--boot', 'forbidden'), ('stage', '--boot', 'forbidden')):
            with self.subTest(args=args):
                r = self.cli(*args)
                self.assertEqual(r.returncode, 2, r.stderr)
                self.assertIn('run.py: error:', r.stderr)
                self.assertNotIn('lab.py: error:', r.stderr)

    def test_old_stage_is_still_explicit(self):
        old=self.cli('--tm120','--help')
        self.assertEqual(old.returncode,0,old.stderr)
        self.assertIn('1.2.0 source-only validation',old.stdout)
        self.assertNotEqual(old.stdout,self.cli('--help').stdout)

    def test_old_host_help_preserved(self):
        explicit = self.cli('--tm03', '--help')
        legacy = self.cli('--host-only', '--help')
        self.assertEqual(explicit.returncode, 0, explicit.stderr)
        self.assertEqual(legacy.returncode, 0, legacy.stderr)
        self.assertEqual(legacy.stdout, explicit.stdout)
        self.assertIn('Check I + v0.15 graphics', explicit.stdout)


if __name__ == '__main__':
    unittest.main()
