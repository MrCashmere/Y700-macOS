// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Real Y700 mode/DP/wake entry points, not a second implementation.
#include <cstdint>
#include <mutex>
using IOLock = std::mutex;
static IOLock *IOLockAlloc() { return new IOLock; }
static void IOLockFree(IOLock *p) { delete p; }
static void IOLockLock(IOLock *p) { p->lock(); }
static void IOLockUnlock(IOLock *p) { p->unlock(); }
static void IOLog(const char *, ...) {}
#include "Bandwidth.inc"
void board_finish() { delete y700bw::guard; }
