"""Extract only the USB3 PHY table from the local TB322FC firmware. No device I/O."""
from pathlib import Path
from hashlib import sha256
import json
import argparse
import struct
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
STOCK = HERE.parents[2] / 'stock/images'


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def firmware(name, digest):
    blob = (STOCK / name).read_bytes()
    require(sha256(blob).hexdigest() == digest, name)
    return blob


def trees(blob):
    version, page, _, _, ramdisk = struct.unpack_from('<5I', blob, 8)
    header, size = struct.unpack_from('<2I', blob, 2096)
    require(blob[:8] == b'VNDRBOOT' and version == 4 and page == 4096, 'vendor_boot header')
    offset = sum((s + page - 1) // page * page for s in [header, ramdisk])
    end = offset + size
    while offset < end:
        magic, length = struct.unpack_from('>II', blob, offset)
        require(magic == 0xd00dfeed and 40 <= length <= end - offset, 'DTB size')
        yield blob[offset:offset + length]
        offset += length


def extract(tmp):
    overlay = firmware('dtbo.img', '4a5dd329a4ae635726d261dff0ad66e3f62506365a6bfe47a282d79d5bb90c1e')
    magic, total, _, stride, count, base = struct.unpack_from('>6I', overlay)
    require(magic == 0xd7b7ab1e and count > 51 and stride == 32, 'DTBO index')
    length, offset = struct.unpack_from('>II', overlay, base + 51 * stride)
    require(offset + length <= total <= len(overlay), 'DTBO bounds')
    (tmp/'o').write_bytes(overlay[offset:offset + length])

    def get(node, key, file='m', fmt='s'):
        return subprocess.check_output(['fdtget', '-t', fmt, file, node, key], cwd=tmp, text=True).strip()

    def ints(node, key, file='m'):
        return [int(x, 16) for x in get(node, key, file, 'x').split()]

    require('Sun QRD SKU2' in get('/', 'model', 'o') and
            ints('/', 'qcom,board-id', 'o') == [0x2000b, 0], 'QRD SKU2 overlay')
    ids = ints('/', 'qcom,msm-id', 'o')
    supported = set(zip(ids[::2], ids[1::2]))
    matched = []
    tables = []
    for i, dt in enumerate(trees(firmware('vendor_boot.img', '6d976a9c766848eaaedd24ccb068b0ac7e413da8290515fa55e34ff743c1933c'))):
        (tmp/'b').write_bytes(dt)
        if tuple(ints('/', 'qcom,msm-id', 'b')) not in supported:
            continue
        subprocess.run(['fdtoverlay', '-i', 'b', '-o', 'm', 'o'], cwd=tmp, check=True)
        sym = lambda name: get('/__symbols__', name)
        handle = lambda name: ints(sym(name), 'phandle')
        phy = sym('usb_qmp_dp_phy')
        require(ints(phy, 'reg') == [0x88e8000, 0x3000] and
                ints(sym('dwc3_0'), 'usb-phy') == handle('eusb2_phy0') + handle('usb_qmp_dp_phy'), 'PHY wiring')
        require(ints(sym('ucsi'), 'gpios') == handle('tlmm') + [29, 0] and
                ints(phy, 'pinctrl-0') == handle('usb3phy_portselect_default') and
                get(sym('usb3phy_portselect_default') + '/mux', 'pins') == 'gpio61' and
                get(sym('usb3phy_portselect_default') + '/mux', 'function') == 'usb_phy', 'mux')
        for key, rail in [('vdd-supply', 'L2D'), ('core-supply', 'L3G')]:
            require(ints(phy, key) == handle(rail), rail)
        require(ints(phy, 'usb3_dp_phy_gdsc-supply') == handle('gcc_usb3_phy_gdsc'), 'GDSC')
        require(ints(phy, 'qcom,qmp-phy-reg-offset') == [
            0x1e14, 0x2108, 0x2114, 0x1e40, 0x1e00, 0x1e44, 0xffff, 8, 4, 28, 0, 16, 0x2000], 'PCS offsets')
        tables.append(ints(phy, 'qcom,qmp-phy-init-seq'))
        matched.append(i)
    require(len(tables) == len(supported) == 8 and all(t == tables[0] for t in tables), 'SoC variants disagree')
    seq = tables[0]
    pairs = list(zip(seq[::2], seq[1::2]))
    require(len(seq) == 332 and sorted(set(seq[::2])) == seq[::2], 'table length/order')
    require(all(off % 4 == 0 and 0x1000 <= off < 0x2200 and value <= 255 for off, value in pairs), 'table bounds')
    require(not {0x1e00, 0x1e14, 0x1e40, 0x1e44}.intersection(seq[::2]), 'unexpected PCS control')
    return matched, pairs


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--stock', type=Path, default=STOCK)
    parser.add_argument('--check', action='store_true', help='compare with the local table without rewriting it')
    args = parser.parse_args()
    STOCK = args.stock
    with tempfile.TemporaryDirectory() as temp:
        matched, pairs = extract(Path(temp))
    data = b''.join(struct.pack('>II', off, v) for off, v in pairs)
    require(sha256(data).hexdigest() == 'a6c090c95db3f5bbd0689b8762887fbc7b59e176939fa92e3d87bb4b67e3877c', 'unexpected USB3 tuning digest')
    local = HERE/'stock_phy.inc'
    table = ''.join('    {0x%04x, 0x%02x},\n' % p for p in pairs).encode('ascii')
    if args.check:
        require(local.read_bytes() == table, 'stock_phy.inc differs from firmware')
    else:
        local.write_bytes(table)
    print(json.dumps(dict(overlay=51, base_dtbs=matched, pairs=len(pairs), sha256_be32=sha256(data).hexdigest())))
