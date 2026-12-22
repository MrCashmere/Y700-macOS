/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * Shared Fastboot reboot-reason and bounded terminal state helpers for
 * UniXNULaunchDxe and UniXNULib (ErhaiBootBridge.c).
 *
 * Requires Checkpoint.h, ErhaiBootBoard.h, BootHandoff.h, ErhaiSdam.h,
 * ErhaiGuardStore.h and UefiRuntimeServicesTableLib.h to be included beforehand.
 */
#ifndef ERHAI_BOOT_TERMINAL_H
#define ERHAI_BOOT_TERMINAL_H

static inline VOID
ErhaiTerminalCheckpoint(struct mailbox *Box, CONST CHAR8 *Tag, CONST CHAR8 *Message)
{
    if (Box != NULL && Box->base != 0) {
        checkpoint(Box, Tag);
        checkpoint(Box, " ");
        checkpoint(Box, Message);
        checkpoint(Box, "\n");
    }
}

static inline EFI_STATUS
ErhaiWriteFastbootRebootReason(struct mailbox *Box, CONST CHAR8 *Tag)
{
    // The reboot-reason cell Linux nvmem-reboot-mode writes for `reboot bootloader`.
    if (ERHAI_REBOOT_REASON_PPID == 0) {
        ErhaiTerminalCheckpoint(Box, Tag, "fastboot unavailable: no reboot-reason cell");
        return EFI_UNSUPPORTED;
    }
    UINT16     Apid   = 0;
    UINT8      Old    = 0;
    EFI_STATUS Status = ErhaiSdamFindEe0Apid(ERHAI_REBOOT_REASON_PPID, &Apid);
    if (!EFI_ERROR(Status)) {
        Status = ErhaiSdamRead8(Apid, ERHAI_REBOOT_REASON_OFFSET, &Old);
    }
    if (!EFI_ERROR(Status)) {
        UINT8 Keep = (UINT8)((1U << ERHAI_REBOOT_REASON_SHIFT) - 1U);
        UINT8 Next = (UINT8)((Old & Keep) | (ERHAI_REBOOT_MODE_BOOTLOADER << ERHAI_REBOOT_REASON_SHIFT));
        Status = ErhaiSdamWriteVerified8(Apid, ERHAI_REBOOT_REASON_OFFSET, Next);
    }
    if (EFI_ERROR(Status)) {
        ErhaiTerminalCheckpoint(Box, Tag, "fastboot failed: reboot-reason write");
        return Status;
    }
    struct boot_guard_io Guard;
    if (!EFI_ERROR(ErhaiGuardInit(&Guard))) {
        (VOID)boot_guard_clear(&Guard);
    }
    ErhaiTerminalCheckpoint(Box, Tag, "fastboot reason written");
    return EFI_SUCCESS;
}

static inline EFI_STATUS
ErhaiEnterFastboot(struct mailbox *Box, CONST CHAR8 *Tag)
{
    EFI_STATUS Status = ErhaiWriteFastbootRebootReason(Box, Tag);
    if (EFI_ERROR(Status)) {
        return Status;
    }
    gRT->ResetSystem(EfiResetCold, EFI_SUCCESS, 0, NULL);
    return EFI_DEVICE_ERROR;
}

static inline UINT64
ErhaiSmc4(UINT64 Fid, UINT64 ArgInfo, UINT64 Arg0, UINT64 Arg1, UINT64 *OutX1)
{
    register UINT64 x0 __asm__("x0") = Fid;
    register UINT64 x1 __asm__("x1") = ArgInfo;
    register UINT64 x2 __asm__("x2") = Arg0;
    register UINT64 x3 __asm__("x3") = Arg1;
    register UINT64 x6 __asm__("x6") = 0;
    for (UINTN Try = 0; Try < 32; ++Try) {
        __asm__ volatile("smc #0"
                         : "+r"(x0), "+r"(x1), "+r"(x2), "+r"(x3), "+r"(x6)
                         :
                         : "x4", "x5", "x7", "x8", "x9", "x10", "x11", "x12",
                           "x13", "x14", "x15", "x16", "x17", "memory");
        if (x0 != 1ULL) {
            break;
        }
        x1 = ArgInfo;
        x2 = Arg0;
        x3 = Arg1;
    }
    if (OutX1 != NULL) {
        *OutX1 = x1;
    }
    return x0;
}

static inline EFI_STATUS
ErhaiEnterEdl(struct mailbox *Box, CONST CHAR8 *Tag)
{
    // Clear PMIC SDAM restart reason back to normal so ABL does not hijack into fastboot/recovery.
    if (ERHAI_REBOOT_REASON_PPID != 0) {
        UINT16 Apid = 0;
        UINT8  Old  = 0;
        if (!EFI_ERROR(ErhaiSdamFindEe0Apid(ERHAI_REBOOT_REASON_PPID, &Apid)) &&
            !EFI_ERROR(ErhaiSdamRead8(Apid, ERHAI_REBOOT_REASON_OFFSET, &Old))) {
            UINT8 Keep = (UINT8)((1U << ERHAI_REBOOT_REASON_SHIFT) - 1U);
            (VOID)ErhaiSdamWriteVerified8(Apid, ERHAI_REBOOT_REASON_OFFSET, (UINT8)(Old & Keep));
        }
    }
    struct boot_guard_io Guard;
    if (!EFI_ERROR(ErhaiGuardInit(&Guard))) {
        (VOID)boot_guard_clear(&Guard);
    }

    // SM8750 TCSR_BOOT_MISC_DETECT (live.dts qcom,dload-mode = <tcsr 0x19000> -> 0x01fd9000),
    // QCOM_DLOAD_EDL = 0x1 (bits [5:0]). Write via QCOM_SCM_IO_WRITE (0xc2000502) and fallback
    // QCOM_SCM_BOOT_SET_DLOAD_MODE (0x42000110).
    UINT64 Cur = 0;
    UINT64 RcRead = ErhaiSmc4(0xc2000501ULL, 0x1ULL, 0x01fd9000ULL, 0ULL, &Cur);
    UINT64 Val = (RcRead == 0ULL) ? ((Cur & ~0x3fULL) | 0x01ULL) : 0x01ULL;
    UINT64 RcWr = ErhaiSmc4(0xc2000502ULL, 0x2ULL, 0x01fd9000ULL, Val, NULL);
    if (RcWr != 0ULL) {
        (VOID)ErhaiSmc4(0x42000110ULL, 0x2ULL, 0x01ULL, 0ULL, NULL);
    }

    ErhaiTerminalCheckpoint(Box, Tag, "edl cookie written; resetting");
    gRT->ResetSystem(EfiResetWarm, EFI_SUCCESS, 0, NULL);
    gRT->ResetSystem(EfiResetCold, EFI_SUCCESS, 0, NULL);
    return EFI_DEVICE_ERROR;
}

static inline enum boot_vbus_state
ErhaiProbeVbusState(VOID)
{
    /*
     * On SM8750/PMIH0108, Linux exposes no HLOS SPMI USBIN/VBUS status
     * peripheral (arch/arm64/boot/dts/qcom/pmih0108.dtsi only has temp-alarm,
     * gpios, and eusb2-repeater; USB VBUS telemetry lives on ADSP charger_pd
     * via drivers/power/supply/qcom_battmgr.c). Without a documented SPMI
     * observer register, return UNKNOWN so terminal recovery enters Fastboot.
     */
#if defined(ERHAI_VBUS_PPID) && (ERHAI_VBUS_PPID != 0)
    UINT16 Apid = 0;
    UINT8  Val  = 0;
    if (EFI_ERROR(ErhaiSdamFindEe0Apid(ERHAI_VBUS_PPID, &Apid)) ||
        EFI_ERROR(ErhaiSdamRead8(Apid, ERHAI_VBUS_OFFSET, &Val))) {
        return BOOT_VBUS_UNKNOWN;
    }
    return ((Val & ERHAI_VBUS_MASK) != 0U) ? BOOT_VBUS_PRESENT : BOOT_VBUS_ABSENT;
#else
    return BOOT_VBUS_UNKNOWN;
#endif
}

static inline VOID
ErhaiEnterTerminalState(struct mailbox *Box, CONST CHAR8 *Tag)
{
    enum boot_terminal_action Action = boot_terminal_action_for(ErhaiProbeVbusState());
    if (Action == BOOT_TERMINAL_SHUTDOWN) {
        ErhaiTerminalCheckpoint(Box, Tag, "terminal shutdown (no VBUS)");
        gRT->ResetSystem(EfiResetShutdown, EFI_SUCCESS, 0, NULL);
        return;
    }
    (VOID)ErhaiEnterFastboot(Box, Tag);
    ErhaiTerminalCheckpoint(Box, Tag, "terminal fastboot failed; shutting down");
    gRT->ResetSystem(EfiResetShutdown, EFI_SUCCESS, 0, NULL);
}

#endif /* ERHAI_BOOT_TERMINAL_H */
