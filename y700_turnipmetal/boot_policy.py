# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Independent TB322FC policy for both halves of the published command line."""
import os
import struct

# Reviewed I aliases after graphics_head(), shared by TM02 and TM03.
CONTROL = """
sheng-smp=1 native-ufs-root=1 offline-apfs-load=1 rootauth=0 sm8750-wifi-iova=1 sm8750-wifi-phy=3
sm8750-wifi-sheng=0x7b sm8750-wifi-country=CN data-persist=2 sm8750-bt=1 bt_pcie_srs=2
bt-transport-override=3 sm8750-usb-shell=0 sm8750-rotate=3 ywl=0 ywa=1 ywn=1 pstore-console=0xafffa0000
pstore-console-size=0x40000 vm_compressor=4 sm8750-usb=2 yut=0 sm8750-usb-net=1 ynt=1
droidvm-timebase-hz=24000000 sm8750-gpu=2 panic_on_crash_disabled=1 acm_fastsim=1 sm8750-wifi=8
stdio-log=apfs_boot_util sm8750-gpu-mem-ws-reserve-mib=1536 yg=1 sm8750-dpu=2 yf=4 yl=1 ys=1
erhai-buttons=1 sm8750-cpuidle=2 sm8750-rtc=1 sm8750-rtc-sdam-offset=0xbc
erhai-reset-cause-sdam=0x6e erhai-panic-record=0xafff20100 sm8750-policy=2 y7bl=2 sm8750-video=6
yvv=1 erhai-port-events=1 yuh=1 sm8750-usbhost=4 yhh=6 yha=1 sm8750-usb-hid=1 erhai-boot-guard=360
erhai-boot-guard-exec=WindowServer erhai-reset-to=normal project-image=1 sm8750-sleep=1
sm8750-llcc-island=0 sm8750-llcc-island-live=1 sm8750-sleep-hall-gpio=0 sm8750-gpu-suspend=1
native-ufs-suspend=1 sm8750-torch=2 sm8750-sensors=4 keepsyms=1
""".split()
# sleep state, DPU cold depth, DMA, charging
PROFILES = {"safe": (2, 0, 0, 0), "charge": (2, 0, 0, 1),
            "panel": (2, 3, 1, 0), "full": (3, 3, 1, 1)}


def command_line(head, tree):
    key = b'erhai-boot-args'.ljust(32, b'\0')
    assert tree.count(key) == 1
    pos = tree.index(key)+32
    size, = struct.unpack_from('<I', tree, pos)
    tail = tree[pos+4:pos+4+size]
    assert size and len(tail) == size and tail[-1:] == b'\0'
    return head.rstrip(b'\0').decode()+' '+tail[:-1].decode()


def graphics_head(head):
    """Only the GPU was replaced wholesale. The I display drivers still use aliases."""
    raw = head.rstrip(b'\0')
    # split_boot_args leaves the last 128 bytes for DarwinLoader menu entries.
    if len(head) != 1024 or len(raw) >= 896 or b'\0' in raw:
        raise ValueError("invalid I boot header")
    tokens = raw.split()
    keys = [t.partition(b'=')[0] for t in tokens]
    retired = {b'ygu=1', b'sm8750-gpu-mem=paged', b'sm8750-gpu-idle=2',
               b'ygd=8', b'sm8750-gpu-cohtest=1'}
    reserve = b'ygw=1536'
    if (len(keys) != len(set(keys)) or not (retired | {reserve}).issubset(tokens)
            or b'sm8750-gpu-mem-ws-reserve-mib' in keys or b'native-gop-display-shot' in keys):
        raise ValueError("missing or conflicting I graphics arguments")
    result = b' '.join(b'sm8750-gpu-mem-ws-reserve-mib=1536' if t == reserve else t
                       for t in tokens if t not in retired)
    if os.environ.get('Y700_TM03'):
        result += b' native-gop-display-shot=1'
    if len(result) >= 896:
        raise ValueError("graphics arguments exceed the boot header budget")
    return result.ljust(1024, b'\0')


def verify_graphics(gpu, kernel):
    """Verify marker ownership in the pinned fileset. Host tests exercise the readers."""
    for segment, names in (
            (gpu, (b'sm8750-gpu-mem-ws-reserve-mib', b'sm8750-gpu-suspend', b'sm8750-gpu-suspend-rails',
                   b'sm8750-llcc-island', b'sm8750-gpu-idle-ms', b'pagani-gpu-llcc', b'pagani-gpu-ifpc', b'sm8750-%s')),
            (kernel, (b'sm8750-llcc-island-live',))):
        for name in names:
            if b'\0'+name+b'\0' not in segment:
                raise ValueError("missing boot argument marker in its owner: "+name.decode())
    for old in (b'ygw', b'ygu', b'ygd', b'sm8750-gpu-user-vm', b'sm8750-gpu-mem', b'sm8750-gpu-idle',
                b'sm8750-gpu-idle-ddr', b'sm8750-gpu-wire-workers', b'sm8750-gpu-cohtest', b'pagani-gpu-cohtest'):
        if b'\0'+old+b'\0' in gpu:
            raise ValueError("unexpected legacy GPU marker: "+old.decode())


def validate(command, *, tm03, profile):
    expected = set(CONTROL)
    if tm03:
        expected.add("native-gop-display-shot=1")
    if profile is None:
        expected.add("sm8750-sleep-state=2")
    else:
        if profile not in PROFILES:
            raise ValueError("unknown PowerKit profile")
        state, cold, dma, charge = PROFILES[profile]
        expected.update((f"sm8750-sleep-state={state}", f"sm8750-dpu-cold={cold}",
                         f"elden-touch-dma={dma}", f"elden-charge-ctrl={charge}",
                         "sm8750-sleep-wake=1", "sm8750-sleep-poll=250",
                         "sm8750-sleep-cancel=1", "native-ufs-suspend-cancel=1"))
        if state == 3:
            expected.add("sm8750-gpu-suspend-rails=0")
    # Consume each complete key/value once, even for duplicates across the ADT boundary.
    for token in command.split(" "):
        if token not in expected:
            raise ValueError(f"unexpected or duplicate boot argument: {token.partition('=')[0]}")
        expected.remove(token)
    if expected:
        raise ValueError(f"missing boot arguments: {sorted(expected)}")
