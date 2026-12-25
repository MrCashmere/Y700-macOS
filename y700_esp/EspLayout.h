// SPDX-License-Identifier: BSD-2-Clause-Patent
// TB322FC TurnipMetal 02. Evaluated only after RootLayout.h has checked all
// entry bounds, non-overlap and both CRCs of the primary GPT.
#pragma once
static bool y700EspName(const uint8_t *e, const char *name)
{
  for (unsigned i = 0; i < 36; ++i) {
    const char ch = *name;
    if (e[56 + 2*i] != ch || e[57 + 2*i]) return false;
    if (ch) ++name;
  }
  return !*name;
}

static PartitionRange y700EspPartition(const uint8_t *table, uint32_t count,
                                       uint64_t lastUsable, uint64_t backup,
                                       const StoreLayout &layout)
{
  // Preserve the installer's Android prefix. All three macOS ranges have
  // to agree with the validated store, including the boot-guard partition.
  static const char *const labels[] = {
    "proinfo", "lenovolock", "lenovocust", "lenovoraw", "ssd", "persist", "misc", "keystore",
    "frp", "super", "vbmeta_system_a", "vbmeta_system_b", "metadata", "rawdump", "pstoredump",
    "userdata", "macos_esp", "macos_nvram", "macos"
  };
  static const uint8_t efi[] = {0x28,0x73,0x2a,0xc1,0x1f,0xf8,0xd2,0x11,0xba,0x4b,0,0xa0,0xc9,0x3e,0xc9,0x3b};
  if (count < 19 || count > 128 || layout.gptEntriesLba != 2 ||
      lastUsable > UINT32_MAX - 5 || backup != lastUsable + 5) return {};
  for (unsigned i = 0; i < count; ++i) {
    const uint8_t *e = table + 128*i;
    if (i >= 19) {
      if (rootEntryUsed(e)) return {};
      continue;
    }
    if (!rootEntryUsed(e) || !rootEntryUsed(e + 16) || !y700EspName(e, labels[i])) return {};
    if (i && le64(e - 128 + 40) >= le64(e + 32)) return {};
    for (unsigned j = 0; j < i; ++j)
      if (!memcmp(e + 16, table + 128*j + 16, 16)) return {};
  }
  const uint8_t *esp = table + 16*128;
  const uint64_t user = le64(esp - 128 + 32), first = le64(esp + 32), last = le64(esp + 40);
  if (memcmp(esp, efi, sizeof(efi)) || le64(esp + 48) ||
      user < 5000000 || user >= 10000000 || le64(esp - 128 + 40) != user + 4194304 - 1 ||
      first != ((user + 4194304 + 2047) & ~2047ULL) || last != first + 262144 - 1 ||
      layout.nvram.first != last + 1 || layout.nvram.last != last + 2048 ||
      layout.macos.first != last + 2049 || layout.macos.last != lastUsable) return {};
  return {first, last};
}
