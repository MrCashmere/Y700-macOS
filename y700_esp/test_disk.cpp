// SPDX-License-Identifier: BSD-2-Clause-Patent
// Run the actual doAsyncReadWrite body against in-memory IOMemoryDescriptor
// and UFS shims, including lease loss between chunks and short copies.
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {
// The ESP is independent of a missing TF card or a failed SD worker.
unsigned gStarted, joins, publications, workers, failures;
static void nativeRamBlockJoinPower(void *) { ++joins; }
static void y700_publish_esp(void *) { assert(joins == 1 && !workers); ++publications; }
static void sdhcWorkerThread() {}
static auto signThreadContinue(void (*fn)()) { return fn; }
static int kernel_thread_start(void (*)(), void *, void **) { ++workers; return 1; }
static void thread_set_thread_name(void *, const char *) { assert(false); }
static void thread_deallocate(void *) { assert(false); }
static void IOLog(const char *) { ++failures; }
static unsigned stateEvent;
static void lck_mtx_unlock(void *m) { assert(m == &stateEvent && stateEvent++ % 3 == 0); }
static void native_ufs_esp_data_power(int on) { assert(stateEvent++ == (on ? 4U : 1U)); }
static void onSystemPowerState(bool on) { assert(stateEvent++ == (on ? 5U : 2U)); }
#include "JoinPower.inc"

using IOReturn = int;
using UInt64 = uint64_t;
using IODirection = unsigned;
enum { kIODirectionIn = 1, kIODirectionOut };
enum { kIOReturnSuccess, kIOReturnBadArgument, kIOReturnNotWritable, kIOReturnNotReady, kIOReturnIOError };
struct IOStorageAttributes {};
struct IOStorageCompletion {
  bool action = true;
  unsigned calls = 0;
  int status = -1;
  uint64_t bytes = 0;
};

bool locked;
int writable;
void IOLockLock(bool *) { assert(!locked); locked = true; }
void IOLockUnlock(bool *) { assert(locked); locked = false; }
struct IOStorage {
  static void complete(IOStorageCompletion *c, int rc, uint64_t size) {
    assert(!locked && c->calls++ == 0);
    c->status = rc;
    c->bytes = size;
  }
};
struct IOMemoryDescriptor {
  unsigned direction;
  std::vector<uint8_t> v;
  bool shortCopy = false;
  uint64_t getLength() { return v.size(); }
  unsigned getDirection() { return direction; }
  uint64_t readBytes(uint64_t pos, void *buf, uint64_t n) {
    assert(locked && pos+n <= v.size());
    if (shortCopy) return n-1;
    memcpy(buf, v.data()+pos, n);
    return n;
  }
  uint64_t writeBytes(uint64_t pos, const void *buf, uint64_t n) {
    assert(locked && pos+n <= v.size());
    if (shortCopy) return n-1;
    memcpy(v.data()+pos, buf, n);
    return n;
  }
};
constexpr uint64_t blocks = 132;
uint8_t media[blocks * 4096];
unsigned calls, failAt, expireAt, regrantAt;
int native_ufs_esp_rw_active() { return writable; }
int native_ufs_esp_read(uint64_t block, uint32_t n, void *buf)
{
  assert(locked && n > 0 && n <= 64 && block+n <= blocks);
  if (++calls == failAt) return 0;
  memcpy(buf, media+block*4096, n*4096);
  return 1;
}
int native_ufs_esp_write(uint64_t block, uint32_t n, const void *buf, int lease)
{
  assert(locked && writable && writable == lease && n > 0 && n <= 64 && block+n <= blocks);
  if (++calls == failAt) { writable = 0; return -1; }
  memcpy(media+block*4096, buf, n*4096);
  if (calls == expireAt) writable = false;
  if (calls == regrantAt) ++writable;
  return 1;
}
struct Driver {
  virtual IOReturn doAsyncReadWrite(IOMemoryDescriptor *, UInt64, UInt64, IOStorageAttributes *,
                                    IOStorageCompletion *) = 0;
};
struct Device : Driver {
  static constexpr unsigned kBlkBytes = 4096u, kChunkBlocks = 64u;
  const uint64_t espBlocks = blocks;
  bool *ioLock = &locked;
  uint8_t buf[kBlkBytes*kChunkBlocks];
  uint8_t *bounce = buf;
#include "DiskTransfer.inc"
};
}

int main()
{
  y700_sd_after_join_power(&gStarted);
  y700_sd_after_join_power(&gStarted);
  assert(joins == 2 && publications == 1 && workers == 1 && failures == 1);
  y700_sd_unlock_after_off(&stateEvent);
  y700_sd_unlock_after_on(&stateEvent);
  assert(stateEvent == 6);
  puts("PASS staged ESP publication before SD worker failure, no duplicate publication");
  Device disk;
  IOMemoryDescriptor d = {kIODirectionOut, std::vector<uint8_t>(130 * 4096)};
  for (unsigned i=0; i<d.v.size(); ++i) d.v[i] = uint8_t(i*7 + (i>>12));
  auto io = [&](uint64_t at, uint64_t n, int status, uint64_t done) {
    calls = 0;
    IOStorageCompletion result;
    const int rc = disk.doAsyncReadWrite(&d, at, n, nullptr, &result);
    assert(!locked);
    if (status == kIOReturnBadArgument) assert(rc == status && !result.calls && !calls);
    else assert(!rc && result.calls == 1 && result.status == status && result.bytes == done*4096);
  };
  io(1,130,kIOReturnNotWritable,0);
  writable = true;
  io(1,0,kIOReturnBadArgument,0);
  io(3,130,kIOReturnBadArgument,0);
  io(UINT64_MAX,1,kIOReturnBadArgument,0);
  io(1,UINT64_MAX,kIOReturnBadArgument,0);
  io(1,131,kIOReturnBadArgument,0);
  d.direction = 3;
  io(1,1,kIOReturnBadArgument,0);
  d.direction = kIODirectionOut;
  disk.ioLock = nullptr;
  io(1,130,kIOReturnNotReady,0);
  disk.ioLock = &locked;
  d.shortCopy = true;
  io(1,130,kIOReturnIOError,0);
  assert(!calls);
  d.shortCopy = false;
  failAt = 2;
  io(1,130,kIOReturnIOError,64);
  assert(!writable);
  writable = 1;
  failAt = 0;
  expireAt = 1;
  io(1,130,kIOReturnNotWritable,64);
  assert(calls == 1 && !writable);
  expireAt = 0;
  writable = true;
  regrantAt = 1;
  io(1,130,kIOReturnNotWritable,64);
  assert(calls == 1 && writable == 2);
  regrantAt = 0;
  io(1,130,0,130);
  assert(calls == 3);
  assert(std::all_of(media,media+4096,[](uint8_t x){return !x;}));
  assert(std::all_of(media+131*4096,media+132*4096,[](uint8_t x){return !x;}));
  const auto expected = d.v;
  d.direction = kIODirectionIn;
  writable = false;
  std::fill(d.v.begin(),d.v.end(),0);
  failAt = 3;
  io(1,130,kIOReturnIOError,128);
  failAt = 0;
  d.shortCopy = true;
  io(1,130,kIOReturnIOError,0);
  d.shortCopy = false;
  io(1,130,0,130);
  assert(calls == 3 && d.v == expected);
  puts("PASS ESP block requests, partial failures, read-only and expiry between chunks");
}
