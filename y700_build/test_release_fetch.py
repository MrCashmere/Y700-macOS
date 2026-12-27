# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Exercise the host fetcher's real arguments and filesystem with an offline curl stand-in."""
import hashlib
from pathlib import Path
import subprocess as sp
import tempfile
import threading
import unittest
from unittest.mock import patch

import fetch

BLOCK = 4 << 20
NAME = 'erhai-prebuilt-kernel.tar.zst'
URL = fetch.URL + '/releases/download/v0.15.0/' + NAME


class Release(unittest.TestCase):
    def setUp(self):
        self.root = Path(self.enterContext(tempfile.TemporaryDirectory()))
        self.path = self.root/NAME
        self.enterContext(patch.object(fetch, 'ROOT', self.root))
        self.payload = bytes([27])*BLOCK + bytes([19])*BLOCK + b'last'
        self.digest = hashlib.sha256(self.payload).hexdigest()
        self.block = BLOCK
        self.calls = []
        self.finish = threading.Event()

    def transfer(self, reply, *, offline=False):
        def fake(command, **kwargs):
            self.assertTrue(kwargs['check'])
            self.assertEqual(command[:4], ['curl', '-q', '--proto', '=https'])
            self.assertEqual(command[-1], URL)
            self.assertEqual(command[command.index('--max-time')+1], '600')
            self.assertEqual(command[command.index('--retry')+1], '3')
            self.assertIn('--retry-all-errors', command)
            output = Path(command[command.index('-o')+1])
            self.assertFalse(self.path.exists())
            if '--range' not in command:
                self.calls.append(None)
                output.write_bytes(self.payload)
                return sp.CompletedProcess(command, 0)
            left, right = map(int, command[command.index('--range')+1].split('-'))
            self.calls.append((left, right))
            limit = int(command[command.index('--max-filesize')+1])
            self.assertEqual(limit, right-left+1 if left else len(self.payload))
            self.assertEqual(right, min(len(self.payload), left+self.block)-1)
            status, headers, data = reply(left, right)
            # The redirect belongs to another response, possibly with its own byte headers.
            hdr = b'HTTP/1.1 302 Found\r\nContent-Length: 0\r\n\r\n'
            hdr += f'HTTP/2 {status}\r\n{headers}\r\n'.encode()
            Path(command[command.index('--dump-header')+1]).write_bytes(hdr)
            output.write_bytes(data)
            return sp.CompletedProcess(command, 0)
        with patch.object(fetch.sp, 'run', side_effect=fake):
            fetch.get(self.path, URL, self.digest, offline, size=len(self.payload))

    def partial(self, left, right):
        return 206, f'Content-Range: bytes {left}-{right}/{len(self.payload)}\r\n', self.payload[left:right+1]

    def test_reverse_completion(self):
        def reply(left, right):
            if left == BLOCK:
                self.assertTrue(self.finish.wait(5), 'expected independent range requests')
            if left == BLOCK*2:
                self.finish.set()
            return self.partial(left, right)
        self.transfer(reply)
        self.assertEqual(self.calls[0], (0, BLOCK-1))
        self.assertCountEqual(self.calls[1:], [(BLOCK, 2*BLOCK-1), (2*BLOCK, len(self.payload)-1)])
        self.assertEqual(self.path.read_bytes(), self.payload)
        self.assertEqual(list(self.root.iterdir()), [self.path])
        self.transfer(reply, offline=True)
        self.assertEqual(len(self.calls), 3)

    def test_fixed_upper_bound_for_large_transfers(self):
        self.block = 1024
        self.payload = b"".join(bytes([n])*self.block for n in range(18))
        self.digest = hashlib.sha256(self.payload).hexdigest()
        workers = set()
        lock = threading.Lock()
        first_batch = threading.Barrier(8, timeout=10)

        def reply(left, right):
            if left:
                with lock:
                    workers.add(threading.get_ident())
                if left <= self.block*8:
                    first_batch.wait()
            return self.partial(left, right)

        with patch.object(fetch, "PIECE", self.block):
            self.transfer(reply)
        self.assertEqual(len(workers), 8)
        self.assertEqual(len(self.calls), 18)
        self.assertEqual(self.path.read_bytes(), self.payload)

    def test_original_pins_drive_selection(self):
        # Exercise the live fetch list without acquiring any inputs, including the single Apple slice.
        with patch.object(fetch, "get") as download, patch.object(fetch, "REVS", {}):
            fetch.fetch(offline=True)
        releases = {a.args[0].name: (a.args[2], a.kwargs["size"]) for a in download.call_args_list
                    if a.args[1].startswith(fetch.URL + "/releases/download/v0.15.0/")}
        self.assertEqual(releases[NAME], ("394b57866975861e43fa8857f1cc5cb7e167cb9c5df83a6045e457634c0410e5", 9129940))
        self.assertEqual(releases["erhai-prebuilt-userland.tar.zst"][1], 4037922)
        self.assertEqual(releases["prebuilt-manifest.json"][1], 3932)
        kernel, = [a for a in download.call_args_list if a.args[0].name == "kernel.zip.part"]
        self.assertIn('--range', kernel.args)
        self.assertNotIn("size", kernel.kwargs)

    def test_server_without_ranges_or_length(self):
        self.transfer(lambda *_: (200, '', self.payload))
        self.assertEqual(self.calls, [(0, BLOCK-1)])
        self.assertEqual(self.path.read_bytes(), self.payload)

    def test_partial_or_mixed_response_is_never_published(self):
        for problem in ('shift', 'total', 'missing', 'duplicate', 'short', 'long', 'changed', 'restart', 'network'):
            def fault(left, right):
                code, headers, data = self.partial(left, right)
                if not left:
                    return code, headers, data
                if problem == 'network':
                    raise sp.CalledProcessError(22, 'curl')
                return {
                    'shift': (code, headers.replace(f' {left}-', f' {left-1}-'), data),
                    'total': (code, headers.replace(f'/{len(self.payload)}', '/1'), data),
                    'missing': (code, '', data),
                    'duplicate': (code, headers+headers, data),
                    'short': (code, headers, data[:-1]),
                    'long': (code, headers, data + b'?'),
                    'changed': (code, headers, b'?'+data[1:]),
                    'restart': (200, '', self.payload),
                }[problem]
            with self.subTest(problem=problem), self.assertRaises((ValueError, sp.CalledProcessError)):
                self.transfer(fault)
            self.assertEqual(list(self.root.iterdir()), [])

    def test_concurrent_publication_cannot_be_overwritten(self):
        def competitor(left, right):
            self.path.write_bytes(b"another fetch")
            return 200, "", self.payload
        with self.assertRaisesRegex(ValueError, "invalid"):
            self.transfer(competitor)
        self.assertEqual(self.path.read_bytes(), b"another fetch")

    def test_offline_miss_and_bad_length_do_not_fetch(self):
        with patch.object(fetch.sp, "run", side_effect=AssertionError):
            with self.assertRaisesRegex(ValueError, "missing"):
                fetch.get(self.path, URL, self.digest, True, size=len(self.payload))
            self.path.write_bytes(self.payload)
            with self.assertRaisesRegex(ValueError, "invalid"):
                fetch.get(self.path, URL, self.digest, False, size=len(self.payload)+1)

    def test_apple_fragment_stays_one_explicit_range(self):
        def fake(command, **kwargs):
            self.assertEqual(command.count('--range'), 1)
            self.assertEqual(command[command.index('--range')+1], '9-12')
            Path(command[command.index('-o')+1]).write_bytes(b'data')
        with patch.object(fetch.sp, 'run', side_effect=fake) as call:
            fetch.get(self.root/'kernel.zip.part', 'https://example.invalid/member',
                      hashlib.sha256(b'data').hexdigest(), False, '--range', '9-12', '--max-filesize', '4')
            self.assertEqual(call.call_count, 1)


if __name__ == '__main__':
    unittest.main()
