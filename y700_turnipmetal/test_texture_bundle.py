# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Offline checks of the signed inventory and cache policy with synthetic files."""
import hashlib
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import texture_bundle as bundle
from y700_ci import evidence


class Bundle(unittest.TestCase):
    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.root = Path(scratch.name).resolve()
        for ctx in (patch.dict(os.environ, {}, clear=True), patch.object(bundle,'CACHE',self.root)):
            ctx.start()
            self.addCleanup(ctx.stop)

    def test_combined_kernel_before_replacement(self):
        lab = bundle.driver.lab
        kernel = b'NativeAdrenoMetalDevice' + bytes(84)
        digest = hashlib.sha256(kernel).hexdigest()
        with patch.object(lab, 'BASE_KC', digest):
            lab.check_combined_kernel(kernel, '0.17.1')
            for wrong, version in ((kernel+b'x', '0.17.1'), (kernel, '0.17.0'),
                                   (kernel, '0.15.0'), (kernel, '0.14.9')):
                with self.subTest(version=version), self.assertRaises(ValueError):
                    lab.check_combined_kernel(wrong, version)
        # Even an internally matched candidate cannot be fed back as the control.
        with patch.object(lab, 'BASE_KC', hashlib.sha256(b'TurnipMetalDevice').hexdigest()):
            with self.assertRaises(ValueError):
                lab.check_combined_kernel(b'TurnipMetalDevice', '0.17.1')

    def test_inventory(self):
        prefix = Path('System/Library/Extensions/TurnipMetal.bundle')
        def files(mapping):
            return {**{str(prefix/'Contents'/k): v for k,v in mapping.items()}, 'other': 'same'}
        def expected(archive, contents=None):
            return bundle.expected(files(bundle.OLD if contents is None else contents), prefix, archive)
        self.assertEqual(set(bundle.OLD), set(bundle.NEW))
        self.assertEqual({k for k in bundle.OLD if bundle.OLD[k]!=bundle.NEW[k]},
                         {'MacOS/TurnipMetal','_CodeSignature/CodeResources'})
        self.assertEqual(expected(None, bundle.NEW), files(bundle.NEW))
        with self.assertRaises(ValueError):
            expected(None)
        hashes = evidence.baseline()['boot_sha256']
        for profile, digest in hashes.items():
            self.assertEqual(expected((profile,digest)), files(bundle.OLD))
            self.assertEqual(expected((profile,'0'*64)), files(bundle.NEW))
            for key,value in hashes.items():
                if key!=profile:
                    self.assertEqual(expected((profile,value)), files(bundle.NEW))
            for var in ('Y700_TM03_PANEL_144', 'Y700_TOUCH_VARIANT'):
                with patch.dict(os.environ,{var:'1'}):
                    self.assertEqual(expected((profile,digest)), files(bundle.NEW))
        for base, archive in ((bundle.NEW,None), (bundle.OLD,('panel','0'*64))):
            with self.assertRaises(ValueError):
                expected(archive, {**base,'extra':'extra'})
            for name in base:
                for value in (None,'0'*64):
                    bad = dict(base)
                    if value is None:
                        del bad[name]
                    else:
                        bad[name] = value
                    with self.assertRaises(ValueError):
                        expected(archive,bad)

    def test_menu(self):
        from y700_powerkit import integration as kit
        exe = str(kit.STATUS)
        current = {exe: 'a'*64, 'resource': 'original'}
        history = {exe: '3e79e8fb675560c20bb4736099cf8128765342eee01822b1a100a1dc5c241556',
                   'resource': 'original'}
        pins = evidence.baseline()['boot_sha256']
        self.assertEqual(set(kit.PROFILES), set(pins)-{'base'})
        for tm03 in (False, True):
            with patch.dict(os.environ, {'Y700_TM03':'1'} if tm03 else {}, clear=True):
                self.assertEqual(kit.expected_menu(current, None), current)
                for profile in (*kit.PROFILES, 'base', 'unknown'):
                    for owner, digest in [*pins.items(), ('new', '0'*64)]:
                        archive = (profile, digest)
                        with self.assertRaises(ValueError):
                            kit.expected_menu({'resource':'original'}, archive)
                        old = tm03 and profile in kit.PROFILES and owner==profile
                        actual = kit.expected_menu(current, archive)
                        self.assertEqual(actual, history if old else current)
                        self.assertNotEqual(actual, current if old else history)
                        self.assertEqual(kit.expected_menu(current, None), current)
                        for var in ('Y700_TM03_PANEL_144', 'Y700_TOUCH_VARIANT'):
                            with patch.dict(os.environ, {var:'1'}):
                                self.assertEqual(kit.expected_menu(current, archive), current)
        self.assertEqual(current, {exe: 'a'*64, 'resource': 'original'})

    def test_release_identity(self):
        import previous_release as prior
        from y700_powerkit import integration as kit
        menu = {str(kit.STATUS): 'a'*64}
        self.assertEqual(len(set(prior.CANDIDATES.values())), 7)
        for (variant, profile), digest in prior.CANDIDATES.items():
            archive = profile, digest
            self.assertFalse(prior.matches(archive))
            flags = {'Y700_TM03_PANEL_144':'1'} if variant == '144' else {'Y700_TOUCH_VARIANT':variant}
            with patch.dict(os.environ, {'Y700_TM03':'1', **flags}):
                self.assertTrue(prior.matches(archive))
                self.assertFalse(prior.thermal.historical(archive))
                self.assertFalse(prior.matches((profile, '0'*64)))
                self.assertFalse(prior.matches(('base' if profile != 'base' else 'safe', digest)))
                self.assertEqual(kit.expected_menu(menu, archive) != menu, profile != 'base')
                with patch.dict(os.environ, {'Y700_TM03_PANEL_144':'1', 'Y700_TOUCH_VARIANT':'gpio'}):
                    self.assertFalse(prior.matches(archive))
            with patch.dict(os.environ, Y700_TM03='1'):
                self.assertFalse(prior.matches(archive))
        with patch.dict(os.environ, Y700_TM03='1'):
            for profile, digest in evidence.baseline()['boot_sha256'].items():
                self.assertTrue(prior.matches((profile, digest)))
                self.assertFalse(prior.matches(('unknown', digest)))

    def test_cache_scope(self):
        original = bundle.driver_path()
        for component in ("MESA", "PREPARED", "INPUTS", "SHADERS", "COMPILER", "DRIVER"):
            with self.subTest(component=component), patch.object(bundle.driver, component, "0"*64):
                self.assertNotEqual(original, bundle.driver_path())
        with patch.object(bundle.driver.lab, "COMPILER", "0"*64):
            self.assertNotEqual(original, bundle.driver_path())
        (self.root/"VERSION").write_text("0.15.0")
        (self.root/"y700_ci").mkdir()
        record = self.root/"y700_ci/baseline.toml"
        record.write_text('board = "one"')
        with patch.object(bundle, "ROOT", self.root):
            first = bundle.driver_path()
            record.write_text('board = "two"')
            second = bundle.driver_path()
            self.assertNotEqual(first, second)
            (self.root/"VERSION").write_text("0.15.1")
            self.assertNotEqual(second, bundle.driver_path())

    def test_cache(self):
        data = b'synthetic'
        digest = hashlib.sha256(data).hexdigest()
        with patch.object(bundle.driver,'DRIVER',digest), patch.object(bundle.sp,'run') as run:
            out = bundle.driver_path()
            with self.assertRaises(ValueError):
                bundle.cached()
            run.assert_not_called()
            out.write_bytes(b'incorrect')
            with self.assertRaises(ValueError):
                bundle.cached()
            run.assert_not_called()
            out.write_bytes(data)
            self.assertEqual(bundle.cached(), data)
            run.assert_not_called()
            out.rename(self.root/'actual')
            out.symlink_to(self.root/'actual')
            with self.assertRaises(ValueError):
                bundle.cached()
            run.assert_not_called()

    def test_isolated_source(self):
        bad = dict(GIT_DIR='unused', GIT_OBJECT_DIRECTORY='other', GIT_COMMON_DIR='common',
                   GIT_ALTERNATE_OBJECT_DIRECTORIES='borrowed', GIT_SHALLOW_FILE='elsewhere')
        env = bundle.source_environment(dict(bad,PYTHONPATH='build-tools'))
        self.assertFalse(env.keys() & bad.keys())
        self.assertEqual(env['PYTHONPATH'],'build-tools')
        store = bundle.store_path()
        info = store/'objects/info'
        info.mkdir(parents=True)
        bundle.independent(store)
        for p in (store/'commondir', info/'alternates', info/'http-alternates'):
            p.write_text('outside')
            with self.assertRaises(ValueError):
                bundle.independent(store)
            p.unlink()
        (store/'objects/pack').symlink_to(self.root,target_is_directory=True)
        with self.assertRaises(ValueError):
            bundle.independent(store)


if __name__=='__main__':
    unittest.main()
