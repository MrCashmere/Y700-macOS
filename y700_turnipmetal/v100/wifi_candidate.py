# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Pair the 26C91 radio, AirLink and build gates with the FC board inputs."""
import io
import json
import os
import tomllib
import strictlog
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


def stage(root, system, out):
    # 26C91 changes the AirLink create callback on both sides as well as the
    # packet-pool ABI. Keep that compilation unit set and its checks together.
    pin = tomllib.loads((HERE/'inputs.toml').read_text())['system']['commit']
    target = out / 'y700-macos'
    target.mkdir(parents=True)
    paths = ['drivers/soc/wifi', 'drivers/common/include', 'drivers/common/irq',
             'drivers/common/smmu', 'drivers/common/log', 'drivers/common/network/include',
             'tests/host-tests.toml', 'tools/build-support/drivers.py', 'LICENSES',
             'tools/build-support/wifi-kexts.py', 'LICENSE', 'NOTICE']
    data = sp.check_output(['git', '--no-replace-objects', '-C', system, 'archive', pin, '--', *paths])
    with tarfile.open(fileobj=io.BytesIO(data)) as archive:
        archive.extractall(target, filter='data')
    wifi = out / WIFI
    # Do not expand the accepted firmware list to OnePlus model variants.
    # Keep the FC generator, the exact board inputs and the matching loader.
    for name in ('boards/erhai/board.toml', 'drivers/soc/wifi/board-header.py', 'drivers/soc/wifi/WifiFirmware.cpp'):
        file = target/name
        file.parent.mkdir(exist_ok=True, parents=True)
        file.write_bytes(sp.check_output(['git', '--no-replace-objects', '-C', root, 'show', BASE+':y700-macos/'+name]))
    verify_airlink(wifi)
    # Match drivers.py's IOKit/network include ordering. The public SDK's
    # reserved slots differ from the network family used by the 26C91 KC.
    network = target/'drivers/common/network/include'
    if ('__PRIVATE_SPI__' not in (network/'IONetworkController.h').read_text() or
            'void enable(' not in (target/'drivers/common/irq/Sm8750Irq.h').read_text()):
        raise ValueError('missing paired network or IRQ interfaces')
    p=wifi/DRIVER
    old=p.read_text();fn=function(old,SEND)
    if fn.count(OLD)!=1:raise ValueError('changed FC mbuf header path')
    p.write_text(old.replace(fn,fn.replace(OLD,NEW)))
    return wifi


def verify_airlink(wifi):
    build = wifi.parents[2] / 'tools/build-support/wifi-kexts.py'
    manifest = json.loads((wifi / 'abi/26C91-mac17j.json').read_text())
    expected = '0c825660283362c6cfaf03a042f4d3e819d1c83d75b9d8fef980db0965157b87'
    origin = manifest['provenance']
    if (origin['build'], origin['kernelcache_sha256']) != ('26C91', expected):
        raise ValueError('AirLink requires the pinned 26C91 desktop collection')
    if {p.name for p in (wifi/'abi').glob('*.json')} != {'26C91-mac17j.json'}:
        raise ValueError('mixed wireless ABI manifests')
    interface = (wifi / 'Sm8750AirLink/Sm8750AirLinkInterface.cpp').read_text()
    activate = function(interface, 'IOReturn Sm8750AirLinkInterface::activate(')
    if not activate.index('setProperty("HiddenInterface", true);') < activate.index('registerService();'):
        raise ValueError('awdl0 must be hidden before service publication')
    queues = (wifi / 'Sm8750AirLink/Sm8750SkywalkQueues.cpp').read_text()
    if ('txPool_ = Sm8750SkywalkPacketPool::withName(' not in queues or
            'rxPool_ = skywalkMakePool(' not in queues or
            "'check-object', '--class', 'Sm8750SkywalkPacketPool'" not in build.read_text() or
            "'check-kc', BASE_KC" not in build.read_text()):
        raise ValueError('mismatched AirLink pool, RX ownership or build recipe')
    return queues


def wireless_tests(wifi, out, cxx):
    queues = verify_airlink(wifi)
    first = queues.index('class Sm8750SkywalkPacketPool :')
    last = queues.index('OSDefineMetaClassAndStructors(Sm8750SkywalkPacketPool', first)
    (out/'airlink-pool.inc').write_text(queues[first:last])
    exe = out/'airlink-pool'
    sp.run([cxx, '-std=c++20', '-Wall', '-Wextra', '-Werror', '-fsanitize=address,undefined',
            '-fno-sanitize-recover=all', '-I', out, HERE/'airlink-pool.cpp', '-o', exe], check=True)
    sp.run([exe], check=True)
    root = wifi.parents[2]
    manifest = tomllib.loads((root/'tests/host-tests.toml').read_text())['test']
    results = {}
    for name in ('wifi-awdl-abi', 'wifi-airlink', 'wifi-datapath', 'wifi-pcie-sleep'):
        recipe, = [x['run'] for x in manifest if x['name'] == name]
        build = out/name
        build.mkdir()
        results[name] = strictlog.execute(['bash', '-eo', 'pipefail', '-c', recipe], out/(name+'.log'),
                                           cwd=root, env=dict(os.environ, OUT=str(build)), timeout=420)
        print(name, results[name], flush=True)
        (out/'wifi-suites.json').write_text(json.dumps(results, indent=2)+'\n')
    if any(row['status'] != 'PASS' for row in results.values()):
        raise RuntimeError('FC wireless regression failed, see logs')
    sp.run(['python3','-B',wifi/'tooling/awdl-abi.py','header','--out',out/'airlink-abi'],check=True)
    if not (out/'airlink-abi/ApplePacketPool26C91.h').is_file():
        raise ValueError('missing 26C91 packet pool declaration')


def exercise(wifi,out,cxx):
    wireless_tests(wifi, out, cxx)
    original=sp.check_output(['git','-C',ROOT,'show',BASE+':'+str(WIFI/DRIVER)]).decode()
    candidate=(wifi/DRIVER).read_text()
    # The existing gate/classifier and queue are byte-for-byte the same;
    # only header presentation changes. Exercise actual source entry points.
    offer=function(original,OFFER)
    if (function(original,SEND).replace(OLD,NEW)!=function(candidate,SEND) or
            offer!=function(candidate,OFFER)):raise ValueError('FC Wi-Fi authorization or queue unexpectedly changed')
    send=function(original,SEND)
    view=function(candidate,SEND).replace('sm8750_wifi_net_send_mbuf','send_view')
    (out/'send.inc').write_text(offer+send+view)
    sp.run(['python3','-B',wifi/'board-header.py',ROOT/'y700-macos/boards/erhai/board.toml',out/'ErhaiWifiBoard.h'],check=True)
    sp.run([cxx,'-std=c++20','-O1','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-fno-sanitize-recover=all',
            '-I',out,'-I',wifi/'Sm8750Wifi',ROOT/'y700_perf/wifi/tx.cpp','-o',out/'wifi-tx'],check=True)
    sp.run([out/'wifi-tx'],check=True)
