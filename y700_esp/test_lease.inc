// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included by the staged RootLayout host harness. All backing storage is RAM.
#include <cerrno>
#include <cstdlib>
#include "../y700-macos/firmware/boot-manager/BootHandoff.h"

namespace {
struct {
  uint64_t entriesLba;
  uint32_t headerCrc, entriesCrc, entryCount;
} gStoreGeometry;
struct { bool ready = true, down = false; } gHost;
static PartitionRange gAllowedEsp, gAllowedData, gAllowedNvram;
static bool layoutReady() { return true; }
static unsigned mode = 2;
static unsigned storeMode() { return mode; }
static constexpr unsigned kXferMax = 1 << 20;
static uint64_t nowTicks = 0;
static unsigned changes, writes;
static volatile uint32_t persist = 2;
static bool regrantInWrite, regrantInSync, noMemory, flushError, writeError, revokeDuringGrant, expireDuringGrant, deferNotice;
static volatile int gPowerJoin;
using thread_call_param_t = void *;
using callback = void (*)(void *, void *);
struct Timer { callback fn; };
using thread_call_t = Timer *;
static constexpr int THREAD_CALL_PRIORITY_KERNEL = 4;
static uint64_t nextExpiry, nextNotice;
static Timer timers[2];
static thread_call_t thread_call_allocate_with_priority(callback fn, void *, int) {
  static unsigned allocated;
  auto *timer = &timers[allocated++ % 2];
  timer->fn = fn;
  return timer;
}
static void thread_call_enter_delayed(thread_call_t timer, uint64_t when) {
  if (timer == timers) nextExpiry = when;
  else nextNotice = when;
}
static void thread_call_enter(thread_call_t timer) { if (!deferNotice) timer->fn(nullptr, nullptr); }
static int issueLease(int seconds);
static int hostSyncCache() {
  if (regrantInSync) assert(!issueLease(0) && issueLease(1) == EBUSY);
  return flushError ? kIOReturnIOError : kIOReturnSuccess;
}
static int hostWrite4k(unsigned lun, uint64_t first, uint32_t n, const void *, bool fua)
{
  assert(!lun && fua && first >= gAllowedEsp.first && first + n - 1 <= gAllowedEsp.last);
  if (regrantInWrite) assert(!issueLease(0) && issueLease(1) == EBUSY);
  ++writes;
  return writeError ? kIOReturnIOError : kIOReturnSuccess;
}
static uint64_t mach_absolute_time() { return nowTicks; }
static constexpr unsigned kSecondScale = 1000000000;
static constexpr unsigned kMillisecondScale = 1000000;
static void clock_interval_to_deadline(uint32_t n, unsigned scale, uint64_t *out)
{
  if (revokeDuringGrant) assert(!issueLease(0));
  if (expireDuringGrant) nowTicks = nextExpiry;
  *out = nowTicks + uint64_t(n) * scale;
}
static void absolutetime_to_nanoseconds(uint64_t ticks, uint64_t *ns) { *ns = ticks; }
static void *IOMalloc(size_t n) { return noMemory ? nullptr : malloc(n); }
static void IOFree(void *p, size_t) { free(p); }
static unsigned guardFail = 2;
static uint8_t records[2][BOOT_GUARD_RECORD_BYTES];
static int native_ufs_nvram_read(unsigned slot, uint8_t *record)
{
  assert(slot < 2);
  memcpy(record, records[slot], sizeof(records[slot]));
  return slot != guardFail;
}
static constexpr int CTLTYPE_INT = 1, CTLFLAG_RW = 2, CTLFLAG_LOCKED = 4, CTLFLAG_OID2 = 8,
                     OID_AUTO = -1, SYSCTL_OID_VERSION = 1;
struct sysctl_req { int *newptr; int result; };
struct sysctl_oid {
  int *oid_parent;
  int oid_number, oid_kind, oid_arg2;
  const char *oid_name;
  int (*oid_handler)(sysctl_oid *, void *, int, sysctl_req *);
  const char *oid_fmt, *oid_descr;
  int oid_version;
};
static int sysctl__machdep_children;
static sysctl_oid *control, *renewControl;
static void (*duringCopyin)();
static int sysctl_handle_int(sysctl_oid *, int *out, int, sysctl_req *req)
{
  req->result = *out;
  if (req->newptr && duringCopyin) duringCopyin();
  if (req->newptr) *out = *req->newptr;
  return 0;
}
static void sysctl_register_oid(sysctl_oid *oid)
{
  assert(oid->oid_kind == (CTLTYPE_INT | CTLFLAG_RW | CTLFLAG_LOCKED | CTLFLAG_OID2));
  if (oid->oid_arg2) renewControl = oid;
  else control = oid;
}
static int renewLease(int seconds)
{
  sysctl_req req = {&seconds, -1};
  return renewControl->oid_handler(renewControl, nullptr, renewControl->oid_arg2, &req);
}
static int issueLease(int seconds)
{
  sysctl_req req = {&seconds, -1};
  return control->oid_handler(control, nullptr, 0, &req);
}
static int remaining()
{
  sysctl_req req = {nullptr, -1};
  assert(!control->oid_handler(control, nullptr, 0, &req));
  return req.result;
}

#include "EspLease.inc"

static void testFirmwareHandoff()
{
  static unsigned bytesToWrite = BOOT_GUARD_RECORD_BYTES;
  const boot_guard_io io = {
    [](void *, unsigned slot, uint8_t *b) { return native_ufs_nvram_read(slot, b) ? 0 : -1; },
    [](void *, unsigned slot, const uint8_t *b) {
      memcpy(records[slot], b, bytesToWrite);
      return bytesToWrite == BOOT_GUARD_RECORD_BYTES ? 0 : -1;
    },
    nullptr
  };
  for (bool early : {false, true}) {
    memset(records, 0, sizeof(records));
    for (unsigned attempt = 1; attempt <= 4; ++attempt) {
      assert(boot_guard_note_launcher(&io) == 1);
      boot_guard prior;
      boot_guard_read(&io, &prior);
      assert(!boot_entry_should_pause("macos", &prior, 1));
      const bool prev = boot_darwin_select_bundle(prior.boot_bin) == BOOT_DARWIN_USE_PREV;
      assert(prev == (attempt >= (early ? 2u : 3u)));
      assert(!boot_darwin_record_attempt(&io, early || prev));
      boot_guard_state observed = {};
      assert(espHandoff(observed) && observed.g.macos == attempt);
      assert(observed.g.boot_bin == (early || attempt > 1 ? 2 : 1));
      gEspHandoff = observed;
      assert(!espClearedSinceHandoff());
    }
    assert(boot_entry_should_pause("macos", &gEspHandoff.g, 1));
    assert(!boot_guard_clear(&io) && espClearedSinceHandoff());
    assert(!boot_guard_clear(&io) && espClearedSinceHandoff());
    boot_guard confirmed;
    boot_guard_read(&io, &confirmed);
    // The loader does not restore a broken primary on a successful PREV boot.
    assert(boot_darwin_select_bundle(confirmed.boot_bin) == BOOT_DARWIN_TRY_PRIMARY);
  }
  // An early fallback latches PREV. Replacing BOOT.BIN alone does not
  // change that decision until the running system confirms this boot.
  memset(records, 0, sizeof(records));
  assert(boot_guard_note_launcher(&io) == 1 && !boot_darwin_record_attempt(&io, 1));
  assert(espHandoff(gEspHandoff) && gEspHandoff.g.boot_bin == 2 && gEspHandoff.g.macos == 1);
  assert(boot_darwin_select_bundle(gEspHandoff.g.boot_bin) == BOOT_DARWIN_USE_PREV);
  assert(boot_entry_should_pause("macos", &gEspHandoff.g, 0));
  assert(!espClearedSinceHandoff() && !boot_guard_clear(&io) && espClearedSinceHandoff());
  assert(boot_guard_note_launcher(&io) == 1 && !boot_darwin_record_attempt(&io, 0));
  assert(espHandoff(gEspHandoff) && gEspHandoff.g.boot_bin == 1 && gEspHandoff.g.macos == 1);
  // Real store writes through sequence wrap on alternate slots.
  const boot_guard empty = {};
  memset(records, 0, sizeof(records));
  boot_guard_encode(&empty, UINT32_MAX - 1, records[1]);
  assert(boot_guard_note_launcher(&io) == 1 && !boot_darwin_record_attempt(&io, 1));
  assert(espHandoff(gEspHandoff) && !gEspHandoff.sequence && gEspHandoff.slot == 1);
  assert(!boot_guard_clear(&io) && espClearedSinceHandoff());
  // Tear every prefix of a handoff and of the subsequent health clear. The
  // firmware can fall back to a single readable slot, but not the updater.
  for (unsigned cut = 0; cut <= BOOT_GUARD_RECORD_BYTES; ++cut) {
    memset(records, 0, sizeof(records));
    assert(boot_guard_note_launcher(&io) == 1 && !boot_darwin_record_attempt(&io, 0));
    assert(boot_guard_note_launcher(&io) == 1);
    bytesToWrite = cut;
    (void)boot_darwin_record_attempt(&io, 1); // DarwinLoader ignores the write status.
    bytesToWrite = BOOT_GUARD_RECORD_BYTES;
    boot_guard_state loaded = {};
    boot_guard_load(&io, &loaded);
    assert(loaded.sequence == 3 || loaded.sequence == 4);
    assert(espHandoff(gEspHandoff) == (loaded.sequence == 4));
    if (loaded.sequence == 3) {
      assert(loaded.g.launcher == 1 && loaded.g.boot_bin == 1 && loaded.g.macos == 1);
      assert(!boot_darwin_record_attempt(&io, 1) && espHandoff(gEspHandoff));
    }
    assert(gEspHandoff.g.boot_bin == 2 && gEspHandoff.g.macos == 2);
    bytesToWrite = cut;
    (void)boot_guard_clear(&io);
    bytesToWrite = BOOT_GUARD_RECORD_BYTES;
    boot_guard_load(&io, &loaded);
    assert(loaded.sequence == 4 || loaded.sequence == 5);
    assert(espClearedSinceHandoff() == (loaded.sequence == 5));
    assert(!boot_guard_clear(&io) && espClearedSinceHandoff());
  }
  puts("PASS all 65 handoff and health-clear cut positions, wrap and primary reselection");
  const boot_guard retry = {0,2,2,0}, impossible = {0,3,3,0};
  boot_guard_encode(&retry, 7, records[0]);
  boot_guard_encode(&impossible, 8, records[1]);
  boot_guard_state bad = {};
  assert(!espHandoff(bad));
  puts("PASS firmware primary retries, PREV before exit and PREV after two failed boots");
}

static void testHandoff()
{
  boot_guard_state handoff = {};
  const boot_guard launch = {1,0,0,0}, primary = {0,1,1,0}, retry = {0,2,2,0}, fallback = {0,2,3,0};
  boot_guard_encode(&primary, 7, records[0]);
  boot_guard_encode(&retry, 8, records[1]);
  assert(espHandoff(handoff) && handoff.slot == 1 && handoff.g.boot_bin == 2);
  guardFail = 1;
  assert(!espHandoff(handoff));  // A stale first attempt is not trustworthy.
  guardFail = 2;
  records[1][13] ^= 1;
  assert(!espHandoff(handoff));
  boot_guard_encode(&retry, 7, records[1]);
  assert(!espHandoff(handoff));
  boot_guard_encode(&retry, 10, records[1]);
  assert(!espHandoff(handoff));
  boot_guard_encode(&fallback, 11, records[0]);
  assert(espHandoff(handoff) && handoff.g.macos == 3);
  boot_guard_encode(&launch, UINT32_MAX, records[1]);
  boot_guard_encode(&retry, 0, records[0]);
  assert(!espHandoff(handoff)); // implausible macOS increment
  const boot_guard earlyPrev = {0,2,1,0};
  boot_guard_encode(&earlyPrev, 0, records[0]);
  assert(!espHandoff(handoff)); // swapped even for a plausible early fallback
  boot_guard_encode(&primary, 0, records[0]);
  assert(!espHandoff(handoff)); // consecutive and CRC-valid, but slots swapped
  boot_guard_encode(&launch, UINT32_MAX, records[0]);
  boot_guard_encode(&primary, 0, records[1]);
  assert(espHandoff(handoff) && handoff.slot == 1 && handoff.sequence == 0);
  records[0][19] = 1;
  boot_guard_put32(records[0] + BOOT_GUARD_RECORD_BODY, boot_guard_crc32(records[0], BOOT_GUARD_RECORD_BODY));
  assert(!espHandoff(handoff));
  boot_guard_encode(&launch, UINT32_MAX, records[0]);
}

static Gpt tm02()
{
  Gpt g;
  g.count = 32;
  g.parts.clear();
  const char *prefix[] = {
    "proinfo","lenovolock","lenovocust","lenovoraw","ssd","persist","misc","keystore",
    "frp","super","vbmeta_system_a","vbmeta_system_b","metadata","rawdump","pstoredump"
  };
  for (unsigned i = 0; i < 15; ++i) g.parts.push_back({kLinux,6+i,6+i,prefix[i]});
  g.parts.push_back({kLinux,5972392,10166695,"userdata"});
  g.parts.push_back({kEsp,10168320,10430463,"macos_esp"});
  g.parts.push_back({kNvram,10430464,10432511,"macos_nvram"});
  g.parts.push_back({kApfs,10432512,g.lastUsable,"macos"});
  return g;
}

static void mirror(const Gpt &g)
{
  auto &h = gBlocks[g.backup];
  h = gBlocks[1];
  put64(&h[24], g.backup);
  put64(&h[32], 1);
  put64(&h[72], g.backup - 4);
  put32(&h[16], 0);
  put32(&h[16], crc32(h.data(),92));
  for (unsigned i = 0; i < 4; ++i) gBlocks[g.backup - 4 + i] = gBlocks[2+i];
}

static void testEsp()
{
  testFirmwareHandoff();
  Gpt g = tm02();
  assert(!find(Gpt{}).layout.esp.first);
  for (unsigned i = 0; i < g.parts.size(); ++i) {
    Gpt bad = g;
    bad.parts[i].name = "other";
    assert(!find(bad).layout.esp.first);
    bad.parts[i].name = "macos_esp";
    if (i != 16) assert(!find(bad).layout.esp.first);
  }
  Gpt bad = g;
  bad.parts[16].type = kLinux;
  assert(!find(bad).layout.esp.first);
  bad = g;
  ++bad.parts[16].first;
  assert(!find(bad).layout.esp.first);
  bad = g;
  bad.parts.push_back({kEsp,700,701,"macos_esp"});
  assert(!find(bad).layout.esp.first);
  for (auto count : {32U, 128U}) {
    g.count = count;
    auto f = find(g);
    assert(f.ok && f.layout.esp.first == g.parts[16].first && f.layout.esp.last == g.parts[16].last);
    gAllowedEsp = f.layout.esp;
    gAllowedData = f.layout.macos;
    gAllowedNvram = f.layout.nvram;
    gStoreGeometry = {f.layout.gptEntriesLba, f.layout.gptHeaderCrc, f.layout.gptEntriesCrc, f.layout.gptEntryCount};
    mirror(g);
    testHandoff();
    gEspPowerSeen = false;
    gEspDataOn = false;
    if (control) control->oid_name = nullptr; // reset a simulated boot
    gEspFacts = {};
    gBlocks[g.backup][16] ^= 1;
    registerEspRwLease();
    Y700EspFacts info = {};
    assert(!native_ufs_esp_info(&info) && (!control || !control->oid_name));
    gBlocks[g.backup][16] ^= 1;
    guardFail = 1;
    registerEspRwLease();
    assert(control && !strcmp(control->oid_name,"elden_esp_rw_lease"));
    assert(renewControl && !strcmp(renewControl->oid_name, "elden_esp_rw_renew"));
    assert(!native_ufs_esp_rw_active() && !remaining());
    assert(issueLease(1) == ENXIO);
    native_ufs_esp_set_notify([]() { ++changes; return true; }, &persist);
    assert(issueLease(1) == ENXIO);
    assert(!gEspFacts.guardValid);
    guardFail = 2;
    control->oid_name = nullptr;
    registerEspRwLease();
    assert(native_ufs_esp_info(&info) && info.guardValid && info.bootAttempts == 1 && info.macosAttempts == 1);
    assert(info.first == g.parts[16].first && info.count == 262144 && info.nvramCount == 2048);
    assert(!native_ufs_esp_info(nullptr));
    assert(issueLease(-1) == EINVAL && issueLease(181) == EINVAL);
    mode = 1;
    assert(issueLease(120) == ENXIO);
    mode = 2;
    assert(issueLease(1) == ENXIO);  // no first IOPM on
    espWake();
    assert(issueLease(1) == ENXIO); // Data child not on yet
    native_ufs_esp_data_power(1);
    gPowerJoin = -1;
    assert(issueLease(1) == ENXIO);  // PM registration failed
    gPowerJoin = 1;
    assert(!espClearedSinceHandoff());
    if (NATIVE_UFS_DATA_WRITES) assert(issueLease(1) == EIO);
    const boot_guard empty = {};
    boot_guard_encode(&empty, 3, records[0]);
    assert(!espClearedSinceHandoff()); // clear from another generation
    boot_guard_encode(&empty, 1, records[0]);
    assert(espClearedSinceHandoff());
    registerEspRwLease();
    assert(native_ufs_esp_info(&info) && info.guardValid && info.bootAttempts == 1 && info.macosAttempts == 1);
    uint8_t page[4096] = {};
    assert(native_ufs_esp_read(0, 1, page) && gReads.back().lba == info.first);
    assert(!native_ufs_esp_read(UINT64_MAX, 1, page) && !native_ufs_esp_read(262143, 2, page));
    assert(!native_ufs_esp_write(0, 1, page, native_ufs_esp_rw_active()));
    if (!NATIVE_UFS_DATA_WRITES) {
      assert(issueLease(120) == ENXIO && !native_ufs_esp_write(0, 1, page, native_ufs_esp_rw_active()));
      espSleep();
      espWake();
      native_ufs_esp_set_notify(nullptr, nullptr);
      continue;
    }
    noMemory = true;
    assert(issueLease(1) == EIO && !remaining());
    noMemory = false;
    for (auto lba : {uint64_t(1), uint64_t(2), g.backup - 4, g.backup}) {
      assert(!issueLease(120) && remaining() == 120);
      gBlocks[lba][4] ^= 1;
      assert(renewLease(1) == EIO && !remaining() && !native_ufs_esp_rw_active());
      gBlocks[lba][4] ^= 1;
      gFailLba = lba;
      assert(issueLease(1) == EIO && !remaining());
      gFailLba = UINT64_MAX;
    }
    unsigned initial = changes;
    assert(renewLease(1) == ENXIO && renewLease(0) == EINVAL && renewLease(181) == EINVAL);
    assert(!issueLease(30) && changes == initial + 1);
    assert(issueLease(180) == EBUSY && remaining() == 30);
    const int original = native_ufs_esp_rw_active();
    assert(!renewLease(180) && remaining() == 180 && changes == initial + 1);
    assert(original && native_ufs_esp_rw_active() == original);
    sysctl_req query = {nullptr, -1};
    assert(!renewControl->oid_handler(renewControl, nullptr, renewControl->oid_arg2, &query) && query.result == 180);
    assert(nextExpiry == nowTicks + uint64_t(180)*kSecondScale);
    thread_call_enter(gEspExpiry);  // a stale timer firing during renewal
    assert(changes == initial + 1 && remaining() == 180);
    ++nowTicks;
    assert(remaining() == 180);
    const unsigned before = writes;
    assert(native_ufs_esp_write(0, 1, page, native_ufs_esp_rw_active()) && native_ufs_esp_write(262143, 1, page, native_ufs_esp_rw_active()));
    assert(!native_ufs_esp_write(UINT64_MAX, 1, page, native_ufs_esp_rw_active()) && !native_ufs_esp_write(0, 257, page, native_ufs_esp_rw_active()));
    assert(!native_ufs_esp_write(262143, 2, page, native_ufs_esp_rw_active()) && !native_ufs_esp_write(262144, 1, page, native_ufs_esp_rw_active()));
    assert(!native_ufs_esp_write(0, 0, page, native_ufs_esp_rw_active()) && !native_ufs_esp_write(0, 1, nullptr, native_ufs_esp_rw_active()));
    assert(writes == before + 2);
    nowTicks += uint64_t(179) * kSecondScale;
    assert(remaining() == 1);
    nowTicks += kSecondScale - 1;
    assert(!remaining() && !native_ufs_esp_write(0, 1, page, native_ufs_esp_rw_active()));
    assert(renewLease(120) == ENXIO && !remaining()); // expiry after user-space check
    thread_call_enter(gEspExpiry);
    assert(changes == initial + 2);
    assert(!issueLease(1));
    expireDuringGrant = true;
    assert(renewLease(3) == EIO && !remaining());
    expireDuringGrant = false;
    assert(!issueLease(1));
    guardFail = 0;
    assert(renewLease(3) == EIO && !remaining());
    guardFail = 2;
    assert(!issueLease(1));
    persist = 5;  // Data degraded after publishing the disk
    assert(!remaining() && !native_ufs_esp_write(0, 1, page, native_ufs_esp_rw_active()) && issueLease(1) == ENXIO);
    persist = 2;
    assert(!remaining() && renewLease(1) == ENXIO);
    assert(!issueLease(1));
    gHost.down = true;
    assert(!native_ufs_esp_read(0, 1, page));
    gHost.down = false;
    assert(!remaining() && renewLease(1) == ENXIO);
    assert(!issueLease(1));
    espTransportFailure(); // hostRecoverRun starts even when recovery succeeds
    assert(!remaining() && renewLease(1) == ENXIO);
    assert(!issueLease(1));
    writeError = true;
    assert(native_ufs_esp_write(0, 1, page, native_ufs_esp_rw_active()) == -1);
    writeError = false;
    assert(!remaining() && renewLease(1) == ENXIO);
    assert(!issueLease(1));
    gFailLba = info.first;
    assert(!native_ufs_esp_read(0, 1, page));
    gFailLba = UINT64_MAX;
    assert(!remaining() && renewLease(1) == ENXIO);
    assert(!issueLease(1));
    regrantInSync = true;
    assert(native_ufs_esp_sync());
    regrantInSync = false;
    assert(!remaining() && !issueLease(1));
    flushError = true;
    assert(!native_ufs_esp_sync());
    flushError = false;
    assert(!remaining() && renewLease(1) == ENXIO);
    assert(!issueLease(1));
    initial = changes;
    espSleep();
    assert(changes == initial + 1);
    assert(!native_ufs_esp_write(0, 1, page, native_ufs_esp_rw_active()) && !native_ufs_esp_read(0, 1, page) && issueLease(1) == ENXIO);
    espWake();
    assert(!remaining() && !native_ufs_esp_write(0, 1, page, native_ufs_esp_rw_active()));
    assert(changes == initial + 1);
    assert(renewLease(120) == ENXIO && !remaining());
    // Cancellation can interrupt PM between Data off and its UFS parent.
    assert(!issueLease(30));
    initial = changes;
    deferNotice = true;
    native_ufs_esp_data_power(0);
    assert(!remaining() && issueLease(1) == ENXIO && !native_ufs_esp_write(0, 1, page, native_ufs_esp_rw_active()));
    native_ufs_esp_data_power(1);
    assert(!remaining() && !issueLease(30) && changes == initial + 2);
    deferNotice = false;
    thread_call_enter(gEspNotice);
    assert(remaining() == 30 && changes == initial + 2);
    native_ufs_esp_data_power(0);
    espSleep();
    espWake();
    assert(!remaining() && issueLease(1) == ENXIO);
    native_ufs_esp_data_power(1);
    assert(renewLease(120) == ENXIO && !remaining());
    assert(!issueLease(30));
    const int oldToken = native_ufs_esp_rw_active();
    regrantInWrite = true;
    assert(native_ufs_esp_write(0, 1, page, oldToken));
    regrantInWrite = false;
    assert(!remaining() && !issueLease(30));
    assert(native_ufs_esp_rw_active() != oldToken && !native_ufs_esp_write(0, 1, page, oldToken));
    // The caller is suspended during copyin and a new lease has already
    // been granted before it returns. The old syscall cannot renew it.
    duringCopyin = []() {
      duringCopyin = nullptr;
      native_ufs_esp_data_power(0);
      espSleep();
      espWake();
      native_ufs_esp_data_power(1);
      assert(!issueLease(20));
    };
    assert(renewLease(120) == ENXIO && remaining() == 20);
    assert(!issueLease(0));
    revokeDuringGrant = true;
    assert(issueLease(1) == EIO && !remaining());
    revokeDuringGrant = false;
    assert(!issueLease(1) && !issueLease(0) && !remaining());
    initial = changes;
    native_ufs_esp_set_notify([]() { ++changes; return false; }, &persist);
    assert(!issueLease(30) && changes == initial + 1);
    assert(nextExpiry == nowTicks + 30ULL*kSecondScale && nextNotice == nowTicks + 100ULL*kMillisecondScale);
    for (unsigned i = 0; i < 5; ++i) thread_call_enter(gEspNotice);
    assert(changes == initial + 3 && remaining() == 30);
    assert(!issueLease(0) && changes == initial + 4);
    native_ufs_esp_set_notify([]() { ++changes; return true; }, &persist);
    thread_call_enter(gEspNotice);
    thread_call_enter(gEspNotice);
    assert(changes == initial + 5 && !remaining());
    assert(!issueLease(30));
    native_ufs_esp_set_notify(nullptr, nullptr);
    native_ufs_esp_set_notify([]() { ++changes; return true; }, &persist);
    assert(!remaining() && renewLease(1) == ENXIO);
    initial = changes;
    native_ufs_esp_set_notify([]() {
      ++changes;
      if (native_ufs_esp_rw_active()) assert(!issueLease(0) && issueLease(5) == EBUSY);
      return true;
    }, &persist);
    assert(!issueLease(3) && !remaining() && changes == initial + 2);
    assert(!gEspAnnounced && !gEspDispatching);
    thread_call_enter(gEspExpiry);
    assert(changes == initial + 2);
    native_ufs_esp_set_notify(nullptr, nullptr);
  }
  puts("PASS TM02 GPT, leases, guards, power, transport errors and bounded notification retries");
}
}
