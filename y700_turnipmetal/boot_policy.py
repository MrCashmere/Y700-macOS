# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Independent TB322FC policy for both halves of the published command line."""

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
