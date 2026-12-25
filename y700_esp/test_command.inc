// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included by the staged coherent_dma.cpp, before main().
namespace {
static bool active;
extern "C" int native_ufs_esp_rw_active(void) { return active; }

static int prepare(uint32_t lba, uint16_t count, uint8_t lun = 0, uint8_t fua = 8, uint8_t opcode = 0x2a)
{
  auto slot = ufsSlot(0);
  memset(slot.ucd, 0, 64);
  slot.ucd[0] = 1;
  slot.ucd[1] = 0x20;
  slot.ucd[2] = lun;
  slot.ucd[16] = opcode;
  slot.ucd[17] = fua;
  putBe32(slot.ucd + 18, lba);
  slot.ucd[23] = uint8_t(count >> 8);
  slot.ucd[24] = uint8_t(count);
  uint64_t deadline = 0;
  uint32_t ocs = 0;
  return hostPrepareTransfer(slot, 1, uint32_t(count)*4096, 1000, &deadline, &ocs);
}

static void testEspCommands()
{
  setupSlots();
  gAllowedEsp = {10168320,10430463};
  assert(prepare(10168320,1) == kIOReturnNotWritable);
  active = true;
  assert(prepare(10168320,1) == kIOReturnSuccess);
  assert(prepare(10430463,1) == kIOReturnSuccess);
  assert(prepare(10168319,2) == kIOReturnNotWritable);
  assert(prepare(10430463,2) == kIOReturnNotWritable);
  assert(prepare(10430464,1) == kIOReturnNotWritable);
  assert(prepare(10168320,1,4) == kIOReturnNotWritable);
  assert(prepare(10168320,1,0,0) == kIOReturnNotWritable);
  assert(prepare(10168320,1,0,8,0x42) == kIOReturnNotWritable);
  assert(prepare(10168320,1,0,8,0x2b) == kIOReturnNotWritable);
  assert(prepare(100,1,0,0) == kIOReturnSuccess);
  active = false;
  assert(prepare(10168320,1) == kIOReturnNotWritable);
  gAllowedEsp = {};
  puts("PASS ESP final UPIU gate");
}
}
