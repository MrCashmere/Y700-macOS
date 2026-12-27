#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""erhai-net against a stand-in for wpa_supplicant's control socket, which answers each request at its sender's address."""
import importlib.machinery
import importlib.util
import os
from pathlib import Path
import socket
import sys
import tempfile
import threading
import unittest
from unittest.mock import patch

REPO = Path(__file__).resolve().parents[2]


def load():
    loader = importlib.machinery.SourceFileLoader('erhai_net', str(REPO / 'boot/installer/erhai-net'))
    spec = importlib.util.spec_from_loader('erhai_net', loader)
    module = importlib.util.module_from_spec(spec)
    loader.exec_module(module)
    return module


class ControlSocket(unittest.TestCase):
    def test_requests_get_their_replies(self):
        net = load()
        with tempfile.TemporaryDirectory() as tmp:
            net.CTRL = Path(tmp)
            server = self.enterContext(socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM))
            server.bind(str(net.CTRL / 'wlan0'))
            replies = {'STATUS': 'wpa_state=COMPLETED\nssid=home\nip_address=10.0.0.2\n'}

            abstract = f'\0erhai-net-{os.getpid()}'
            sender_name = abstract.encode()
            if sys.platform == 'darwin':
                # Darwin has no Linux abstract namespace. Check the address
                # supplied by the client before using a private pathname.
                sender_name = str(net.CTRL / 'client')

                class Client(socket.socket):
                    def bind(client, address):
                        self.assertEqual(address, abstract)
                        super().bind(sender_name)

                self.enterContext(patch.object(net.socket, 'socket', Client))
            wpa = net.Supplicant('wlan0')
            self.addCleanup(wpa.sock.close)
            exchanges = []

            def answer():
                for _ in replies:
                    request, sender = server.recvfrom(4096)
                    reply = replies[request.decode()].encode()
                    sent = server.sendto(reply, sender)
                    exchanges.append((request, sender, sent))
            thread = threading.Thread(target=answer, daemon=True)
            thread.start()
            self.assertEqual(wpa.status(), {'wpa_state': 'COMPLETED', 'ssid': 'home', 'ip_address': '10.0.0.2'})
            thread.join(5)
            self.assertFalse(thread.is_alive())
            self.assertEqual(exchanges, [(b'STATUS', sender_name, len(replies['STATUS'].encode()))])


if __name__ == '__main__':
    unittest.main()
