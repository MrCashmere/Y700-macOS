# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Promote FC's measured TX header-view optimization into actual driver source."""
import io
from pathlib import Path
import subprocess as sp
import tarfile

HERE=Path(__file__).resolve().parent
ROOT=HERE.parents[1]
BASE='7fd1e81b41c9795f7cb82776fdac843db0c66813'
WIFI=Path('y700-macos/drivers/soc/wifi')
DRIVER=Path('Sm8750Wifi/Sm8750Wifi.cpp')
SEND='extern "C" int sm8750_wifi_net_send_mbuf('
OFFER='template <class Copy>\nstatic int offerFrame('
OLD="""  uint8_t header[kNativeEapolHeaderBytes] = {};
  const uint32_t headerBytes = length < sizeof header ? length : uint32_t(sizeof header);
  if (mbuf_copydata(packet, 0, headerBytes, header) != 0) {
    __atomic_add_fetch(&gNetSendSize, 1u, __ATOMIC_RELAXED);
    return EMSGSIZE;
  }"""
NEW="""  // Borrow only the present first-segment header during synchronous
  // classification; accepted payload is still copied into owned queue memory.
  uint8_t scratch[kNativeEapolHeaderBytes];
  const uint32_t headerBytes = length < sizeof scratch ? length : uint32_t(sizeof scratch);
  const auto *header = mbuf_len(packet) >= headerBytes
                         ? static_cast<const uint8_t *>(mbuf_data(packet)) : nullptr;
  if (!header) {
    if (mbuf_copydata(packet, 0, headerBytes, scratch) != 0) {
      __atomic_add_fetch(&gNetSendSize, 1u, __ATOMIC_RELAXED);
      return EMSGSIZE;
    }
    header = scratch;
  }"""


def function(text,name):
    if text.count(name)!=1:raise ValueError('unexpected FC Wi-Fi entry '+name)
    a=text.index(name)
    return text[a:text.index('\n}\n',a)+3]


def stage(root,out):
    out.mkdir()
    b=sp.check_output(['git','-C',root,'archive',BASE,'--',WIFI])
    with tarfile.open(fileobj=io.BytesIO(b)) as a:a.extractall(out,filter='data')
    wifi=out/WIFI
    p=wifi/DRIVER
    old=p.read_text();fn=function(old,SEND)
    if fn.count(OLD)!=1:raise ValueError('changed FC mbuf header path')
    p.write_text(old.replace(fn,fn.replace(OLD,NEW)))
    return wifi


def exercise(wifi,out,cxx):
    original=sp.check_output(['git','-C',ROOT,'show',BASE+':'+str(WIFI/DRIVER)]).decode()
    candidate=(wifi/DRIVER).read_text()
    # The existing gate/classifier and queue are byte-for-byte the same;
    # only header presentation changes. Exercise actual source entry points.
    offer=function(original,OFFER)
    if offer!=function(candidate,OFFER):raise ValueError('FC Wi-Fi authorization or queue unexpectedly changed')
    send=function(original,SEND)
    view=function(candidate,SEND).replace('sm8750_wifi_net_send_mbuf','send_view')
    (out/'send.inc').write_text(offer+send+view)
    sp.run(['python3','-B',wifi/'board-header.py',ROOT/'y700-macos/boards/erhai/board.toml',out/'ErhaiWifiBoard.h'],check=True)
    sp.run([cxx,'-std=c++20','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I',out,'-I',wifi/'Sm8750Wifi',ROOT/'y700_perf/wifi/tx.cpp','-o',out/'wifi-tx'],check=True)
    sp.run([out/'wifi-tx'],check=True)
