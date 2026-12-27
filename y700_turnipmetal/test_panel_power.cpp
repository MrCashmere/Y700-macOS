// SPDX-License-Identifier: BSD-2-Clause-Patent
// The staged copy worker must confirm the backlight blank before asking the DPU to sleep.
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

using IOReturn = int;
constexpr int kIOReturnSuccess = 0, kIOReturnIOError = -1, kIOReturnTimeout = -2, kIOReturnNotReady = -3;
std::string calls;
int blank, sleepResult, wakeResult;
struct OSDictionary { void release() {} };
struct IOService {
    static OSDictionary *serviceMatching(const char *) { calls += "T"; return nullptr; }
    static IOService *copyMatchingService(OSDictionary *) { return nullptr; }
    void release() {}
    int callPlatformFunction(const char *name, bool, void *on, void *, void *, void *) {
        if (!std::strcmp(name,"ErhaiBacklightDisplay")) { calls += "B"; return blank; }
        assert(!std::strcmp(name, "Sm8750DpuPanel"));
        calls += on ? "W" : "S";
        return on ? wakeResult : sleepResult;
    }
} dpu, lamp;
namespace erhaibacklight {
const char *kFunctionDisplay = "ErhaiBacklightDisplay";
IOService *service() { return &lamp; }
}
namespace erhaitouch {
const char *kFunctionPanel = "ErhaiTouchPanel", *kServiceClass = "ErhaiTouchHID";
}
#define OSSafeReleaseNULL(x) do { if (x) (x)->release(); (x) = nullptr; } while (0)
#define GOPLOG(...) ((void)0)
struct NativeGopDisplay {
    bool fPanelNeedsWake = false, fPanelBacklightOnly = false, fBacklightCallout = true, fDpuNightShift = true;
    bool fPanelWantsTouch = true;
    IOService *fPanelTouch = nullptr;
    IOService *dpuService(bool) { return &dpu; }
    void nightShiftCall(const char *key) { assert(!std::strcmp(key,"Sm8750DpuNightShiftModeSet")); calls += "P"; }
    void setPanelPower(bool, uintptr_t, uintptr_t);
};
#include "PanelPower.inc"

int main() {
    for (int result : {kIOReturnSuccess, kIOReturnIOError, kIOReturnTimeout, kIOReturnNotReady}) {
        NativeGopDisplay panel;
        calls.clear();
        blank = kIOReturnNotReady;
        panel.setPanelPower(false, 1, 2);
        assert(calls == "B" && !panel.fPanelNeedsWake);
        blank = kIOReturnSuccess;
        sleepResult = result;
        panel.setPanelPower(false, 1, 2);
        assert(calls == "BBS");
        const bool wake = result == kIOReturnSuccess || result == kIOReturnIOError;
        assert(panel.fPanelNeedsWake == wake && panel.fPanelBacklightOnly == (result == kIOReturnTimeout));
        panel.setPanelPower(true, 1, 2);
        assert(calls == (wake ? "BBSW" : "BBSP") && !panel.fPanelNeedsWake);
        panel.setPanelPower(true, 1, 2);
        assert(calls == (wake ? "BBSWP" : "BBSPP"));
    }
    std::puts("PASS panel blank refusal, confirmed blank before sleep, exactly one wake and PCC replay");
}
