// SPDX-License-Identifier: BSD-2-Clause-Patent
// Display I3 03-dpu-counts, compiled alongside the Y700-specialized DpuFlip.o.
// The three private symbols and the KernelHw layout are pinned by f11.py.
#ifndef Y700_COUNTS_HOST_TEST
#include <sys/errno.h>
#include <sys/sysctl.h>
#include <libkern/libkern.h>
SYSCTL_DECL(_machdep);
extern "C" uint64_t armcpu_spi_count(uint32_t);
extern "C" volatile bool gServing asm("__ZN9sm8750dpu12_GLOBAL__N_18gServingE");
extern "C" volatile uint64_t gVsyncSeq asm("__ZN9sm8750dpu12_GLOBAL__N_19gVsyncSeqE");
extern "C" const volatile unsigned char hw[] asm("__ZN9sm8750dpu12_GLOBAL__N_13gHwE");
#endif

namespace {
constexpr uint32_t intid(uint32_t spi) { return spi + 32; }
uint64_t displayIrqs()
{
  // KernelHw::irqCount and SpiLine::count. Do not call irqLive(), which
  // mutates the lost-interrupt guard. An unattached or down line counts zero.
  if (!hw[0x98] || !hw[0x45]) return 0;
  return armcpu_spi_count(intid(83));  // KernelHw::attachIrq uses flip::kSpiMdss
}

// Snapshot existing counters only. No MMIO, no polling, no extra IRQ work.
int idleCountsSysctl(struct sysctl_oid *, void *, int, struct sysctl_req *req)
{
  if (req->newptr) return EPERM;
  if (!__atomic_load_n(&gServing, __ATOMIC_ACQUIRE)) return ENODEV;
  const uint64_t vsync = __atomic_load_n(&gVsyncSeq, __ATOMIC_ACQUIRE);
  const uint64_t display = displayIrqs();
  const uint64_t storage = armcpu_spi_count(intid(265));  // UFS, Erhai.h
  const uint64_t usb = armcpu_spi_count(intid(133));      // DWC3, Sm8750UsbHw.h
  char line[160];
  const int n = snprintf(line, sizeof line, "vsync %llu display %llu ufs %llu usb %llu",
      (unsigned long long)vsync, (unsigned long long)display,
      (unsigned long long)storage, (unsigned long long)usb);
  if (n < 0 || size_t(n) >= sizeof line) return EIO;
  return SYSCTL_OUT(req, line, size_t(n) + 1);
}
} // namespace

// Replace just the first sysctl_register_oid call in registerCleanSkipSysctl.
extern "C" void y700_register_idle_counts(struct sysctl_oid *original)
{
  static struct sysctl_oid idle;
  idle.oid_parent = &sysctl__machdep_children;
  idle.oid_number = OID_AUTO;
  idle.oid_kind = int(CTLTYPE_STRING | CTLFLAG_RD | CTLFLAG_LOCKED | CTLFLAG_OID2);
  idle.oid_name = "sm8750_dpu_idle_counts";
  idle.oid_handler = idleCountsSysctl;
  idle.oid_fmt = "A";
  idle.oid_descr = "Y700 cumulative VSync and display, UFS, DWC3 interrupts";
  idle.oid_version = SYSCTL_OID_VERSION;
  sysctl_register_oid(&idle);
  sysctl_register_oid(original);
}
