"""Read only the TB322FC source-side display/USB evidence. No device access."""
from hashlib import sha256
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
from tempfile import TemporaryDirectory

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[1]))
from stock_phy import firmware, require, trees

VENDOR = '6d976a9c766848eaaedd24ccb068b0ac7e413da8290515fa55e34ff743c1933c'
DTBO = '4a5dd329a4ae635726d261dff0ad66e3f62506365a6bfe47a282d79d5bb90c1e'
SYMBOLS = ['dp_parser_dsc', 'dp_parser_fec', 'dp_parser_widebus',
           'dp_display_validate_mode', 'dp_ctrl_fec_setup', 'dp_panel_get_dto_params',
           'dp_catalog_panel_dsc_cfg', 'dp_catalog_panel_pps_flush',
           'dp_panel_update_pps', 'sde_dsc_populate_dsc_config', 'sde_hw_dsc_bind_pingpong_blk']


def display_module(blob, root):
    page, size = struct.unpack_from('<I8xI', blob, 12)
    require(page == 4096 and blob[page:page+4] == bytes.fromhex('02214c18'), 'ramdisk')
    ramdisk = subprocess.check_output(['lz4', '-dc'], input=blob[page:page+size])
    module = subprocess.check_output(['tar', '-xOf', '-', 'lib/modules/msm_drm.ko'], input=ramdisk)
    path = root / 'display.ko'
    path.write_bytes(module)
    symbols = subprocess.check_output(['llvm-nm', '--defined-only', path], text=True)
    present = {line.split()[-1] for line in symbols.splitlines() if line.strip()}
    require(set(SYMBOLS) <= present, 'display module differs')
    # These offsets are anchored to this one local release. Check the
    # caller's actual word count, not just the 128-byte PPS buffer size.
    digest = sha256(module).hexdigest()
    require(digest == '0fbd5be7280842c9257c71dbf3ada5ac9b240b53afe18793e38ed035c216fc8b', 'module version')
    functions = ('dp_panel_hw_cfg,dp_catalog_panel_dsc_cfg,dp_catalog_audio_enable,'
                 'dp_catalog_audio_config_acr,dp_catalog_audio_config_sdp')
    code = subprocess.check_output(['llvm-objdump', '-d', '--no-show-raw-insn',
                                    '--disassemble-symbols=' + functions, path], text=True)
    instructions = {int(m[1], 16): ' '.join(m[2].split()) for m in
                    re.finditer(r'^[ \t]*([0-9a-f]+):[ \t]+(.+)$', code, re.M)}
    # Inspect the panel and audio LINK windows, stream 0 only.
    facts = {
        0x1ee48: 'mov w3, #128', 0x1ee54: 'mov w8, #88',
        0x1ee58: 'str w8, [x21, #344]', 0x1ee60: 'ldr w9, [x8, #344]',
        0x1ee6c: 'lsr w10, w9, #2', 0x1ee7c: 'str w10, [x8, #476]',
        0x15ba4: 'sub x20, x19, #576', 0x15c58: 'sub x9, x19, #552',
        0x15c74: 'csel w24, wzr, w8, eq', 0x15ec0: 'ldr w8, [x19, #476]',
        0x15ecc: 'add w22, w24, #424', 0x15f14: 'add w22, w22, #4',
        0x15f18: 'cmp x25, x8', 0x12f24: 'sub x9, x0, #488', 0x12f30: 'sub x21, x0, #512',
        0x12fc8: 'mov w2, #512', 0x1309c: 'mov w2, #528',
        0x13130: 'add w22, w25, #552', 0x131e4: 'add w21, w25, #556',
    }
    for addr, expected in facts.items():
        require(instructions.get(addr) == expected, f'check {addr:#x}: {instructions.get(addr)}')
    return dict(sha256=digest, symbols=SYMBOLS, pps_buffer_bytes=128, pps_written_bytes=88,
                pps_link_first=hex(424), pps_link_last_word=hex(424+88-4),
                audio_link_cfg=hex(512), audio_link_acr=hex(528), sdp_cfg=[hex(552), hex(556)])


def read_tree(path):
    return subprocess.check_output(['dtc', '-qqq', '-I', 'dtb', '-O', 'dts', path], text=True)


def cells(node, name):
    value = re.search(r'^\s*' + re.escape(name) + r'\s*=\s*<([^>]+)>;', node, re.M)
    require(value, 'missing ' + name)
    return [int(s, 0) for s in re.split(r'[,\s]+', value[1]) if s]


def node(tree, label):
    # dtc resolves exported labels. Only examine this node's own properties.
    match = re.search(r'^(?P<indent>\t*)' + label + r': [^\n{]+\{\n', tree, re.M)
    require(match, 'missing node ' + label)
    body = tree[match.end():].split('\n' + match['indent'] + '};', 1)[0]
    return '\n'.join(l for l in body.splitlines() if l.startswith(match['indent'] + '\t')
                     and not l.startswith(match['indent'] + '\t\t'))


def inspect(tree):
    dp, mdp, phy, usb = [node(tree, k) for k in ('sde_dp', 'mdss_mdp', 'usb_qmp_dp_phy', 'dwc3_0')]
    for part in (dp, mdp, phy, usb):
        require('status = "disabled"' not in part, 'disabled controller')
    flags = ['dsc-feature-enable', 'fec-feature-enable', 'dsc-continuous-pps',
             'widebus-enable', '4ppc-enable', 'mst-enable']
    for flag in flags:
        require('qcom,' + flag + ';' in dp, flag)
    require(cells(dp, 'reg')[0]==0xaf54000, 'DPTX0')
    require(cells(dp, 'usb-phy') == cells(phy, 'phandle') == cells(usb, 'usb-phy')[-1:], 'shared PHY')
    require('maximum-speed = "super-speed-plus";' in usb, 'DWC3 maximum-speed')
    require('qcom,sde-dsc-hw-rev = "dsc_1_2";' in mdp, 'DSC revision')
    base = cells(mdp, 'qcom,sde-dsc-off')
    enc = cells(mdp, 'qcom,sde-dsc-enc')
    require(len(base) == len(enc) and len(set(zip(base, enc))) == len(base), 'encoder table')
    return dict(dp_flags=flags, dp_max_pclk_khz=cells(dp, 'qcom,max-pclk-frequency-khz')[0],
                dp_altmode_port=cells(dp, 'qcom,altmode-dev')[-1], shared_phy=hex(cells(phy, 'reg')[0]),
                usb_maximum_speed='super-speed-plus', dsc_revision='1.2',
                dsc_linewidth=cells(mdp, 'qcom,sde-dsc-linewidth')[0],
                dsc_offsets=[hex(x) for x in sorted(set(base))], encoder_entries=len(enc))


def scan(root):
    # Same input identities and overlay as ../../stock_phy.py. No cached DTS.
    vendor = firmware('vendor_boot.img', VENDOR)
    dtbo = firmware('dtbo.img', DTBO)
    magic, total, _, stride, count, base = struct.unpack_from('>6I', dtbo)
    require(magic == 0xd7b7ab1e and count > 51 and stride == 32, 'DTBO')
    length, pos = struct.unpack_from('>II', dtbo, base+51*stride)
    require(pos + length <= total <= len(dtbo), 'overlay bounds')
    overlay, dtb, merged = (root / k for k in ('o', 'b', 'm'))
    overlay.write_bytes(dtbo[pos:pos+length])
    def get(path, prop):
        raw = subprocess.check_output(['fdtget', '-t', 'x', path, '/', prop], text=True)
        return tuple(int(v, 16) for v in raw.split())
    require(get(overlay, 'qcom,board-id') == (0x2000b, 0), 'SKU2')
    ids = get(overlay, 'qcom,msm-id')
    pairs = set(zip(ids[::2], ids[1::2]))
    results = {}
    for i, b in enumerate(trees(vendor)):
        dtb.write_bytes(b)
        if get(dtb, 'qcom,msm-id') not in pairs:
            continue
        subprocess.run(['fdtoverlay', '-i', dtb, '-o', merged, overlay], check=True)
        results[i] = inspect(read_tree(merged))
    require(len(results) == len(pairs) == 8 and all(v == results[2] for v in results.values()),
            'inconsistent board variants')
    return dict(overlay=51, base_dtbs=list(results), source=results[2], msm_drm=display_module(vendor, root))


if __name__ == '__main__':
    with TemporaryDirectory() as temp:
        print(json.dumps(scan(Path(temp)), indent=2))
