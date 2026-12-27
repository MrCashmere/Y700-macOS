# SPDX-License-Identifier: BSD-2-Clause-Patent
# Origin: yzddmr6/onepluspad-2pro-macos 41fde04d4c6bb0d15316476abf31aff46b3aaf00 (cached Date fixture).
# Origin: yzddmr6/onepluspad-2pro-macos 47c79691ea5aec00eea9b3cda12cc7fc61147e69 (read failure cases).
"""Offline installer reads with in-memory responses and shell functions standing in for all pipeline stages."""
import base64
from collections import deque
import contextlib
import gzip
import http.client
import io
import itertools
from pathlib import Path
import runpy
import shlex
import subprocess
import sys
import unittest
from unittest import mock

REPO = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(REPO / 'tools/installer'))
import main
import setup_server
from transport import Serial


class HttpClock(unittest.TestCase):
    date = 'Thu, 24 Dec 2026 03:38:31 GMT'

    def setUp(self):
        self.net = runpy.run_path(str(REPO / 'boot/installer/erhai-net'))
        self.http = self.enterContext(mock.patch('http.client.HTTPConnection'))
        self.connection = self.http.return_value
        self.now = self.enterContext(mock.patch('time.time', return_value=0))
        self.enterContext(mock.patch('time.clock_settime', create=True, side_effect=AssertionError))
        self.enterContext(mock.patch('socket.socket', side_effect=AssertionError))
        self.run = self.enterContext(mock.patch('subprocess.run', return_value=mock.Mock(returncode=0)))
        self.err = self.enterContext(contextlib.redirect_stderr(io.StringIO()))

    def reply(self, date=date, age=None, status=204):
        response = self.connection.getresponse.return_value
        response.status = status
        response.getheader.side_effect = {'Date': date, 'Age': age}.get
        self.net['set_clock']()

    def test_cached_date_rolls_over_in_utc_on_the_original_head(self):
        self.reply(age='86401')
        self.http.assert_called_once_with('connectivitycheck.gstatic.com', timeout=10)
        self.connection.request.assert_called_once_with('HEAD', '/generate_204')
        self.run.assert_called_once()
        self.assertEqual(self.run.call_args.args[0], ['date', '-u', '-s', '2026-12-25 03:38:32'])
        self.connection.close.assert_called_once()
        self.assertTrue(self.run.call_args.kwargs['check'])
        self.assertEqual(self.err.getvalue(), '')

    def test_age_is_optional_and_the_cutoff_is_strict_in_both_directions(self):
        for age, stamp in [(None, 1798083511), ('0', 1798083511), ('40291', 1798123802)]:
            for offset in (-61, -60, 60, 60.25, 61):
                with self.subTest(age=age, offset=offset):
                    self.run.reset_mock()
                    self.now.return_value = stamp + offset
                    self.reply(age=age)
                    self.assertEqual(self.run.call_count, int(abs(offset) > 60))

    def test_unusable_replies_never_reach_date(self):
        cases = [dict(date=value) for value in (None, 'invalid', self.date[:-4], self.date + ', ' + self.date)]
        cases += [dict(age=value) for value in ('', '-1', '+1', '1.0', '1_0', '1, 2', '９', '2147483648', '9' * 80)]
        cases += [dict(status=302), dict(status=500), dict(date='Fri, 31 Dec 9999 23:59:59 GMT', age='1')]
        for case in cases:
            with self.subTest(case=case):
                self.run.reset_mock()
                self.err.seek(0)
                self.err.truncate()
                self.reply(**case)
                self.run.assert_not_called()
                self.assertEqual(self.err.getvalue(), 'HTTP clock unavailable\n')

    def test_request_and_date_errors_remain_nonfatal(self):
        for error in (TimeoutError(), http.client.BadStatusLine('invalid')):
            with self.subTest(error=error):
                self.connection.getresponse.side_effect = error
                self.reply()
                self.run.assert_not_called()
        self.connection.getresponse.side_effect = None
        self.run.side_effect = [OSError(), subprocess.CalledProcessError(1, 'date')]
        self.reply()
        self.reply()
        self.assertEqual(self.connection.close.call_count, 4)
        self.assertEqual(self.err.getvalue(), 'HTTP clock unavailable\n' * 4)

    def wire_reply(self, fields, status=b'HTTP/1.1 204 No Content'):
        def getresponse():
            sock = mock.Mock()
            sock.makefile.return_value = io.BytesIO(status + b'\r\n' + fields)
            reply = self.connection.response_class(sock, method='HEAD')
            self.addCleanup(reply.close)
            reply.begin()
            return reply
        self.connection.response_class = http.client.HTTPResponse
        self.connection.getresponse.side_effect = getresponse
        self.net['set_clock']()

    def test_folded_age_cannot_move_an_accurate_clock_back(self):
        self.now.return_value = 1798123802
        for indent in (b' ', b'\t'):
            with self.subTest(indent=indent):
                self.run.reset_mock()
                with contextlib.redirect_stderr(io.StringIO()) as err:
                    self.wire_reply(b'Date: ' + self.date.encode() + b'\r\nVia: 1.1 cache\r\n' + indent + b'Age: 40291\r\n\r\n')
                self.run.assert_not_called()
                self.assertEqual(err.getvalue(), 'HTTP clock unavailable\n')

    def test_status_is_three_ascii_digits_even_after_continue(self):
        fields = b'Date: ' + self.date.encode() + b'\r\n\r\n'
        for prefix in (b'', b'HTTP/1.1 100 Continue\r\n\r\n'):
            for code in (b'2_04', b'+204', b'0204', b'204'):
                with self.subTest(prefix=prefix, code=code):
                    self.run.reset_mock()
                    with contextlib.redirect_stderr(io.StringIO()) as err:
                        self.wire_reply(fields, prefix + b'HTTP/1.1 ' + code + b' No Content')
                    self.assertEqual(self.run.call_count, int(code == b'204'))
                    self.assertEqual(err.getvalue(), '' if code == b'204' else 'HTTP clock unavailable\n')

    def test_eof_and_malformed_headers_cannot_shorten_or_hide_age(self):
        date = b'Date: ' + self.date.encode() + b'\r\n'
        for tail in (b'', b'Age: 402', b'Age: 40291\r\n', b'Age: 40291\r\n\r',
                     b'broken\r\nAge: 40291\r\n\r\n', b'Age: 40291\v\r\n\r\n',
                     b'Age: 402\rnew: 91\r\n\r\n', b'Age: 40291\n\r\n'):
            with self.subTest(tail=tail):
                self.run.reset_mock()
                with contextlib.redirect_stderr(io.StringIO()) as err:
                    self.wire_reply(date + tail)
                self.run.assert_not_called()
                self.assertEqual(err.getvalue(), 'HTTP clock unavailable\n')

    def test_http_spaces_and_tabs_are_not_part_of_the_date_or_age(self):
        for tail, stamp in [(b'Age:\t 40291\t \r\n', '14:50:02'), (b'Age: 402\r\n', '03:45:13'), (b'', '03:38:31')]:
            with self.subTest(tail=tail):
                self.run.reset_mock()
                self.wire_reply(b'Date: \t' + self.date.encode() + b' \t\r\n' + tail + b'\r\n')
                self.run.assert_called_once()
                self.assertEqual(self.run.call_args.args[0], ['date', '-u', '-s', '2026-12-24 ' + stamp])

    def test_clock_warning_is_logged_without_failing_the_join_or_copying_other_text(self):
        self.reply(date=None)
        server = setup_server.Server(lambda line: None)
        server.confirm = lambda: dict(screen='confirm')
        self.run.return_value.stdout = 'other output\n' + self.err.getvalue()
        server.connect('fixture', '')
        self.assertEqual(server.current()['screen'], 'confirm')
        self.assertIn('HTTP clock unavailable', server.log.text())
        self.assertNotIn('other output', server.log.text())

    def test_failed_dhcp_does_not_request_a_clock(self):
        wpa = mock.Mock(ifname='fixture')
        wpa.request.return_value = 'OK'
        wpa.status.return_value = {'wpa_state': 'COMPLETED'}
        self.run.return_value.returncode = 1
        with self.assertRaisesRegex(SystemExit, 'dhcp'):
            self.net['connect'](wpa, 'fixture', '')
        self.http.assert_not_called()
        self.run.assert_called_once()


def encoded(data, bad_crc=False):
    raw = bytearray(gzip.compress(data, mtime=0))
    if bad_crc:
        raw[-8] ^= 1
    return base64.encodebytes(raw).decode('ascii')


def damaged_count(sent, received):
    # The count changes in transit but keeps the sender's CRC and ISIZE.
    original = gzip.compress(f'{sent}\n'.encode(), mtime=0)
    changed = gzip.compress(f'{received}\n'.encode(), mtime=0)
    return base64.b64encode(changed[:-8] + original[-8:]).decode('ascii')


class SerialReads(unittest.TestCase):
    def setUp(self):
        self.channel = Serial.__new__(Serial)
        self.channel.run = mock.Mock()
        self.app = main.Installer.__new__(main.Installer)
        self.app.channel = self.channel
        self.output = io.BytesIO()
        self.open = self.enterContext(mock.patch.object(Path, 'open'))
        self.open.return_value.__enter__.return_value = mock.Mock(wraps=self.output)
        self.open.return_value.__enter__.return_value.fileno.return_value = 42
        self.sync = self.enterContext(mock.patch('os.fsync'))
        self.enterContext(contextlib.redirect_stdout(io.StringIO()))

    def checked_source(self, command):
        """Check both filters before inspecting the source command in the simulated channel."""
        prefix = 'exec 4>&1; rc=$(exec 3>&1; { ('
        for stage in ('base64', 'gzip -c'):
            suffix = '); echo $? >&3; } | ' + stage + ' >&4) || exit $?; exit "${rc:-1}"'
            self.assertTrue(command.startswith(prefix))
            self.assertTrue(command.endswith(suffix))
            command = command[len(prefix):-len(suffix)]
        return command

    def source(self, data, reply=encoded):
        def read(command, **options):
            if command.startswith('sha256sum '):
                return '0' * 64 + '  fixture'
            if command.startswith('gzip -c <'):
                return reply(data)
            command = self.checked_source(command)
            if command.startswith('wc -c <'):
                return encoded(f'{len(data)}\n'.encode())
            self.assertTrue(command.startswith('dd '))
            fields = dict(word.split('=', 1) for word in shlex.split(command) if '=' in word)
            start = int(fields['skip']) * int(fields['bs'])
            return reply(data[start:start + int(fields['count']) * int(fields['bs'])])
        self.channel.run.side_effect = read

    def test_only_the_damaged_tail_is_requested_again(self):
        first = bytes(range(256)) * 16384
        damage = iter([True, False])
        self.source(first + b'z', lambda part: encoded(part, part.endswith(b'z') and next(damage)))
        self.channel.download('a file', 'copy')
        self.assertEqual(self.output.getvalue(), first + b'z')
        commands = [call.args[0] for call in self.channel.run.call_args_list]
        self.assertEqual(self.checked_source(commands[0]), "wc -c <'a file'")
        self.assertEqual(self.channel.run.call_args_list[0].kwargs['timeout'], 600)
        self.assertEqual([int(c.split(' skip=')[1].split()[0]) for c in commands[1:]], [0, 1024, 1024])
        for call in self.channel.run.call_args_list[1:]:
            self.assertIn("dd if='a file' bs=4096", call.args[0])
            self.assertIn('count=1024', call.args[0])
            self.assertEqual(call.kwargs['timeout'], 600)
        self.open.assert_called_once_with('xb')
        self.sync.assert_called_once_with(42)

    def test_empty_file_needs_only_its_size(self):
        self.source(b'')
        self.channel.download('empty', 'copy')
        self.assertEqual(self.channel.run.call_count, 1)
        self.assertEqual(self.checked_source(self.channel.run.call_args.args[0]), 'wc -c <empty')
        self.open.assert_called_once_with('xb')
        self.assertEqual(self.output.getvalue(), b'')
        self.sync.assert_called_once_with(42)

    def test_only_one_complete_count_is_accepted_even_for_zero(self):
        zero = gzip.compress(b'0\n', mtime=0)
        for reply in (encoded(b'0\n', True), base64.b64encode(zero[:-1]).decode(),
                      base64.b64encode(zero + zero).decode(), encoded(b'0\n') + '!', '0', '4194304'):
            with self.subTest(reply=reply):
                self.channel.run.reset_mock()
                self.channel.run.return_value = reply
                with self.assertRaisesRegex(RuntimeError, 'Invalid file size'):
                    self.channel.download('file', 'copy')
                self.channel.run.assert_called_once()
                self.open.assert_not_called()
                self.sync.assert_not_called()

    def test_corrupted_counts_cannot_skip_all_or_whole_pieces(self):
        for sent, received in [(35260, 0), (41943040, 4194304), (8388608, 4194304)]:
            with self.subTest(sent=sent, received=received):
                def read(command, **options):
                    if command.startswith('wc -c <'):
                        return str(received)
                    command = self.checked_source(command)
                    if command.startswith('wc -c <'):
                        return damaged_count(sent, received)
                    self.assertTrue(command.startswith('dd '))
                    return encoded(bytes(4194304))

                self.channel.run.reset_mock()
                self.channel.run.side_effect = read
                with self.assertRaises(RuntimeError):
                    self.channel.download('fixture', 'copy')
                self.assertEqual(self.channel.run.call_count, 1)
                self.open.assert_not_called()
                self.sync.assert_not_called()

    def test_five_short_replies_do_not_leave_a_partial_file(self):
        self.source(bytes(4194304) + b'z', lambda part: encoded(part.removesuffix(b'z')))
        with self.assertRaisesRegex(RuntimeError, 'byte 4194304.*5 times'):
            self.channel.download('file', 'copy')
        self.assertEqual(self.channel.run.call_count, 7)
        self.open.assert_not_called()

    def test_fifth_reply_can_recover_after_invalid_and_oversized_data(self):
        good = encoded(b'x')
        self.channel.run.side_effect = [encoded(b'1\n'), good + '!', encoded(b'xx'), encoded(b'x', True), good[:-9], good]
        self.channel.download('file', 'copy')
        self.assertEqual(self.channel.run.call_count, 6)
        self.assertEqual(self.output.getvalue(), b'x')

    def test_malformed_size_and_missing_source_fail_before_creating_a_file(self):
        invalid = (b'-1\n', b'1_0\n', b'1 2\n', b'', b'\n', b'00\n', b'+1\n', b'0', b'0\n0\n', b'0 \n',
                   b'18446744073709551616\n', b'1' * 21 + b'\n', b' ' * 4096 + b'0\n', b'9' * 5000 + b'\n')
        for reply in ('-1', '1_0', '1 2', '', RuntimeError('missing'), *map(encoded, invalid)):
            with self.subTest(reply=reply):
                self.open.reset_mock()
                self.channel.run.reset_mock()
                self.channel.run.side_effect = [reply]
                with self.assertRaisesRegex(RuntimeError, 'Download of .* failed'):
                    self.channel.download('file', 'copy')
                self.channel.run.assert_called_once()
                self.open.assert_not_called()

    def test_invalid_serial_replies_never_finish_an_update_preview(self):
        # Exercise cli -> update -> check_memory -> download -> run -> line, with no real port or work directory.
        self.app.apply = False
        self.app.connect = mock.Mock()
        self.app.fb = mock.Mock()
        self.app.fb.variable.return_value = 'a'
        self.app.finish_preview = mock.Mock(wraps=self.app.finish_preview)
        self.channel.run = Serial.run.__get__(self.channel)
        self.channel.fd = mock.sentinel.port
        self.enterContext(mock.patch.object(main, 'Installer', return_value=self.app))
        self.enterContext(mock.patch('os.umask'))
        self.enterContext(mock.patch('tempfile.TemporaryDirectory', return_value=contextlib.nullcontext('fixture')))
        self.enterContext(mock.patch.object(Path, 'read_bytes', side_effect=self.output.getvalue))
        self.enterContext(mock.patch('select.select', return_value=([self.channel.fd], [], [])))
        start = b'BEGIN I1\n' + encoded(b'1\n').encode() + b'END I1'
        cases = [(start + suffix + b'\n', 1, RuntimeError) for suffix in
                 (b' ', b'', b' 7', b' -1', b' +0', b' 0_0', b' 00', b' 7 0', b' 0 ', b'  0', b' x')]
        cases += [(b'BEGIN I1\n' + encoded(b'1\n').encode() + b'END I2 0\n', 1, RuntimeError),
                  (b'BEGIN I1\n' + b'9' * 5000 + b'\nEND I1 0\n', 1, RuntimeError),
                  (b'BEGIN I1\n' + encoded(b'9' * 5000 + b'\n').encode() + b'END I1 0\n', 1, RuntimeError),
                  (start + b' 0\nBEGIN I2\n' + encoded(b'x').encode() + b'END I2 \n', 2, RuntimeError),
                  (start + b' 0', 1, ConnectionError),
                  (b'BEGIN I1\n0\nEND I1 0\n', 1, RuntimeError),
                  (b'BEGIN I1\n' + damaged_count(35260, 0).encode() + b'\nEND I1 0\n', 1, RuntimeError)]
        for wire, sent, expected in cases:
            with self.subTest(tail=wire[-24:]):
                self.open.reset_mock()
                self.channel.partial, self.channel.lines, self.channel.sequence = b'', deque(), 0
                self.channel.write, self.channel.close = mock.Mock(), mock.Mock()
                self.app.finish_preview.reset_mock()
                self.channel.reboot_bootloader = mock.Mock()
                with mock.patch('os.read', side_effect=[wire[:3], wire[3:-2], wire[-2:], b'']), \
                        self.assertRaises((RuntimeError, ValueError, ConnectionError)) as error:
                    main.cli(['update', '--serial', 'fixture', '--bundle', 'fixture'])
                self.channel.reboot_bootloader.assert_not_called()
                self.app.finish_preview.assert_not_called()
                self.channel.close.assert_called_once()
                self.assertIsInstance(error.exception, expected)
                self.assertEqual(self.channel.write.call_count, sent)
                self.open.assert_not_called()

    def test_serial_logs_may_start_with_end_without_a_frame_token(self):
        self.channel.sequence = 0
        self.channel.write = mock.Mock()
        self.channel.line = mock.Mock(side_effect=[b'BEGIN I1', b'END INSTALLER LOG', b'END I1 0'])
        self.assertEqual(Serial.run(self.channel, 'fixture'), 'END INSTALLER LOG')

    def test_console_lines_with_numeric_prefix_are_not_end_frames(self):
        # installer/device can return raw console logs. A complete decimal
        # sequence field, followed by a separator, distinguishes the server.
        for text in (b'END I2C transfer', b'END I1C', b'END I12C 0', b'END I12345_status'):
            with self.subTest(text=text):
                self.channel.sequence = 0
                self.channel.write = mock.Mock()
                self.channel.line = mock.Mock(side_effect=[b'BEGIN I1', text, b'END I1 0'])
                self.assertEqual(Serial.run(self.channel, 'fixture'), text.decode())
        for text in (b'END I1\t0', b'END I12 0', b'END I01 0', b'END I1', b'END I1 7 0'):
            with self.subTest(text=text):
                self.channel.sequence = 0
                self.channel.line = mock.Mock(side_effect=[b'BEGIN I1', text, b'END I1 0'])
                with self.assertRaisesRegex(RuntimeError, 'Invalid serial command status'):
                    Serial.run(self.channel, 'fixture')

    def test_command_failure_is_not_a_damaged_reply(self):
        for error in (TimeoutError(), ConnectionError(), RuntimeError('command failed'), ValueError('bad status')):
            with self.subTest(error=error):
                self.channel.run.reset_mock()
                self.source(b'x', mock.Mock(side_effect=error))
                with self.assertRaises(type(error)):
                    self.channel.download('file', 'copy')
                self.assertEqual(self.channel.run.call_count, 2)
                self.open.assert_not_called()

    def shell_model(self, shell, stages, command, listing, **env):
        script = command.replace(' < /run/blocks', '').replace(' 2>/dev/null', '').replace(' <fixture', '')
        self.assertNotIn('<', script)
        self.assertNotIn('/', script)
        self.assertNotIn('>', script.replace('>&', ''))
        return subprocess.run([shell, '-c', stages + script], env={'PATH': '', **env}, input=listing, capture_output=True)

    def test_read_pipelines_stream_only_the_last_stage_on_bash_and_dash(self):
        commands = []

        def collect(command, **options):
            if 'data' in options:
                self.listing = options['data']
                return ''
            self.assertEqual(options['timeout'], 600)
            self.assertTrue(options['quiet'])
            commands.append((command, getattr(self, 'listing', b'')))
            return encoded(b'1\n' if 'wc -c <' in command else b'x')

        self.channel.run.side_effect = collect
        self.app.table = mock.Mock()
        self.app.table.part.return_value.number = 1
        with mock.patch.dict(main.CFG, disk='fixture'):
            self.channel.download('fixture', 'copy')
            self.app.macos_blocks([1, 3], 'gzip -c | base64')
            self.app.macos_blocks([1, 3], 'sha256sum')
        self.assertEqual(len(commands), 4)
        stages = r"""
wc() { printf 'count\n'; }
dd() { printf 'block%s\n' "$start"; }
gzip() { while IFS= read -r x; do printf 'z%s\n' "$x"; done; }
base64() { while IFS= read -r x; do printf 'b%s\n' "$x"; done; }
sha256sum() { while IFS= read -r x; do printf 's%s\n' "$x"; done; }
"""
        expected = [b'bzcount\n', b'bzblock\n', b'bzblock1\nbzblock3\n', b'sblock1\nsblock3\n']
        for shell in ('/bin/bash', '/bin/dash'):
            for (command, listing), output in zip(commands, expected, strict=True):
                with self.subTest(shell=shell, output=output):
                    result = self.shell_model(shell, stages, command, listing)
                    self.assertEqual((result.returncode, result.stdout, result.stderr), (0, output, b''))

    def test_install_fixture_distinguishes_digest_readback_from_page_data(self):
        host = runpy.run_path(str(REPO / 'tests/installer/test_install.py'))
        self.app.table = mock.Mock()
        self.app.table.part.return_value.number = 1
        self.app.channel = host['FakeSerial'](self.app.table, b'')
        for digest in (host['FakeSystem'].written, '0' * 64):
            with mock.patch.object(host['FakeSystem'], 'readback', digest):
                self.assertEqual(self.app.macos_blocks([1, 2, 9], 'sha256sum'), digest + '  -')
                self.assertEqual(self.app.channel.run(self.app.channel.commands[-1] + ' extra'), '')
                self.assertEqual(self.app.macos_blocks([1, 2, 9], 'gzip -c | base64'), '')

    def test_pipeline_failures_stop_on_the_first_command(self):
        # Only shell builtins run. The first of two disjoint ranges fails, the next would succeed.
        stages = """
wc() { printf w >&2; [ "$fail" != wc ]; }
dd() { printf d >&2; if [ "$fail" = dd ] && [ "$start" != 3 ]; then return 7; fi; }
gzip() { [ "$fail" != gzip ]; }
base64() { [ "$fail" != base64 ]; }
sha256sum() { [ "$fail" != sha256sum ]; }
"""

        def run(command, **options):
            if 'wc -c <' in command and path != 'size':
                return encoded(b'1\n')
            if 'data' in options:
                self.listing = options['data']
                return ''
            result = self.shell_model(shell, stages, command, self.listing, fail=fail)
            self.assertEqual(result.stdout, b'')
            attempts.append((result.returncode, result.stderr))
            if result.returncode:
                raise RuntimeError('pipeline failed')
            return encoded(b'')

        self.channel.run.side_effect = run
        self.app.table = mock.Mock()
        self.app.table.part.return_value.number = 1
        self.enterContext(mock.patch.dict(main.CFG, disk='fixture'))
        for path, failures in [('size', ('wc', 'gzip', 'base64')), ('file', ('dd', 'gzip', 'base64')),
                               ('pages', ('dd', 'gzip', 'base64')), ('readback', ('dd', 'sha256sum'))]:
            for shell, fail in itertools.product(('/bin/bash', '/bin/dash'), failures):
                with self.subTest(shell=shell, path=path, fail=fail):
                    attempts = []
                    self.listing = b''
                    with self.assertRaisesRegex(RuntimeError, 'pipeline failed'):
                        if path in ('size', 'file'):
                            self.channel.download('fixture', 'copy')
                        elif path == 'pages':
                            self.app.read_macos([1, 3])
                        else:
                            self.app.macos_blocks([1, 3], 'sha256sum')
                    reads = b'w' if path == 'size' else b'd' if path == 'file' or fail == 'dd' else b'dd'
                    self.assertEqual(attempts, [(7 if fail == 'dd' else 1, reads)])
                    self.open.assert_not_called()
                    self.assertFalse(hasattr(self.app, 'blocks_read'))

    def test_failed_reads_report_the_exit_status_without_echoing_partial_data(self):
        self.channel.run = Serial.run.__get__(self.channel)
        self.channel.write = mock.Mock()
        self.app.table = mock.Mock()
        partial = encoded(b'partial fixture').strip()
        for path in ('file', 'pages'):
            with self.subTest(path=path):
                self.channel.sequence = 0
                self.channel.line = mock.Mock(side_effect=[
                    b'BEGIN I1', encoded(b'1\n').strip().encode() if path == 'file' else b'READY', b'END I1 0',
                    b'BEGIN I2', partial.encode(), b'END I2 7'])
                with self.assertRaises(RuntimeError) as error:
                    if path == 'file':
                        self.channel.download('fixture', 'copy')
                    else:
                        self.app.read_macos([1])
                self.assertNotIn(partial, str(error.exception))
                self.assertIn('exit status 7', str(error.exception))
                self.assertEqual(self.channel.sequence, 2)
                self.open.assert_not_called()

    def test_valid_crc_and_length_do_not_replace_the_whole_file_digest(self):
        self.source(b'abc')
        self.open.side_effect = [self.open.return_value, io.BytesIO(b'abc')]
        with self.assertRaisesRegex(ValueError, 'backup transfer mismatch'):
            self.app.fetch_esp('fixture', 'copy')
        self.assertEqual(self.output.getvalue(), b'abc')
        self.assertEqual(self.channel.run.call_count, 3)

    def test_sorted_unique_pages_retry_the_bad_group_and_count_once(self):
        pages = {n: n.to_bytes(4, 'little') * 1024 for n in [2, *range(100, 1125)]}
        blocks = list(pages)
        tail = b''.join(pages[n] for n in blocks[1024:])
        replies = iter(['!', encoded(tail)[:-10], encoded(tail)])
        groups = []

        def read(command, **options):
            if 'data' in options:
                runs = [map(int, line.split()) for line in options['data'].splitlines()]
                groups.append([n for start, count in runs for n in range(start, start + count)])
                return ''
            self.assertTrue(self.checked_source(command).endswith('done < /run/blocks'))
            self.assertEqual(options['timeout'], 600)
            return next(replies) if 1124 in groups[-1] else encoded(b''.join(pages[n] for n in groups[-1]))
        self.app.table = mock.Mock()
        self.channel.run.side_effect = read
        self.assertEqual(self.app.read_macos([]), {})
        self.assertEqual(self.app.read_macos([*reversed(blocks), 2, 1124]), pages)
        self.assertEqual(self.app.blocks_read, len(blocks))
        self.assertEqual(groups, [blocks[:1024]] + [blocks[1024:]] * 3)

    def test_short_metadata_still_refuses_the_preview_without_counting_pages(self):
        self.app.blocks_read = 7
        self.app.macos_blocks = mock.Mock(return_value=encoded(bytes(4095)))
        with self.assertRaises(ValueError):
            self.app.read_macos([4])
        self.assertEqual(self.app.macos_blocks.call_count, 5)
        self.assertEqual(self.app.blocks_read, 7)

    def test_only_complete_gzip_can_report_a_size_refusal(self):
        too_long = bytes(4097)
        raw = gzip.compress(too_long, mtime=0)
        for kind, reply, error in [('intact', encoded(too_long), ValueError),
                                   ('bad crc', encoded(too_long, True), RuntimeError),
                                   ('cut footer', base64.b64encode(raw[:-1]).decode(), RuntimeError),
                                   ('missing stream', '', RuntimeError),
                                   ('trailing bytes', base64.b64encode(raw + b'!').decode(), RuntimeError)]:
            with self.subTest(kind=kind):
                self.app.macos_blocks = mock.Mock(return_value=reply)
                with self.assertRaises(error):
                    self.app.read_macos([1])
                self.assertEqual(self.app.macos_blocks.call_count, 5)
                self.assertFalse(hasattr(self.app, 'blocks_read'))

    def test_corrupt_metadata_is_a_transport_error_even_after_good_pages(self):
        self.app.macos_blocks = mock.Mock(side_effect=[encoded(bytes(4194304))] + [encoded(bytes(4096), True)] * 5)
        with self.assertRaisesRegex(RuntimeError, 'block 1024.*5 times'):
            self.app.read_macos(range(1025))
        self.assertEqual(self.app.macos_blocks.call_count, 6)
        self.assertFalse(hasattr(self.app, 'blocks_read'))


if __name__ == '__main__':
    unittest.main()
