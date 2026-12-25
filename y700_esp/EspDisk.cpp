// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026 chenyuhao0628 and contributors.
// Portions derived from onepluspad-2pro-macos: Copyright (c) 2026 yzddMr6 and contributors.
// Adapted for TM02 from Legion 63bb0b66 patch 07. See ../LICENSES/legion-y700-gen4-macos.txt.
#include <IOKit/IOLib.h>
#include <IOKit/storage/IOBlockStorageDevice.h>
#include <IOKit/storage/IOStorage.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <libkern/c++/OSBoolean.h>
#include "DiskIdentity.h"
#include "EspInterface.h"

extern "C" volatile uint64_t native_ram_block_bytes;
extern "C" volatile uint32_t native_data_persist_state;

// Leased Read-Only-by-Default block device for LUN0 macos_esp (4096-byte sectors, Content Hint = EFI).
class EldenEspDisk;
static EldenEspDisk *gEldenEspDisk = nullptr;

class EldenEspDisk : public IOBlockStorageDevice {
  OSDeclareDefaultStructors(EldenEspDisk)
  uint64_t espBlocks = 0;
  static constexpr uint32_t kBlkBytes = 4096u, kChunkBlocks = 64u;
  uint8_t *bounce = nullptr;
  IOLock *ioLock = nullptr;
public:
  bool configure(uint64_t firstLba, uint64_t blocks) {
    if (firstLba < 6000000ULL || !blocks) return false;
    ioLock = IOLockAlloc();
    bounce = static_cast<uint8_t *>(IOMallocZero(size_t(kChunkBlocks) * kBlkBytes));
    if (!ioLock || !bounce) return false;
    espBlocks = blocks;
    return true;
  }
  void free() override {
    if (gEldenEspDisk == this) { native_ufs_esp_set_notify(nullptr, nullptr); gEldenEspDisk = nullptr; }
    if (bounce) { IOFree(bounce, size_t(kChunkBlocks) * kBlkBytes); bounce = nullptr; }
    if (ioLock) { IOLockFree(ioLock); ioLock = nullptr; }
    IOBlockStorageDevice::free();
  }
  bool notifyMediaChanged() {
    return messageClients(kIOMessageMediaParametersHaveChanged) == kIOReturnSuccess;
  }
  IOReturn doEjectMedia() override { return kIOReturnUnsupported; }
  IOReturn doFormatMedia(UInt64) override { return kIOReturnNotWritable; }
  UInt32 doGetFormatCapacities(UInt64 *, UInt32) const override { return 0; }
  char *getVendorString() override { return const_cast<char *>("Elden"); }
  char *getProductString() override { return const_cast<char *>("macos_esp OTA"); }
  char *getRevisionString() override { return const_cast<char *>("1.0"); }
  char *getAdditionalDeviceInfoString() override { return const_cast<char *>("lease-gated FAT32 ESP"); }
  IOReturn reportBlockSize(UInt64 *value) override { *value = kBlkBytes; return kIOReturnSuccess; }
  IOReturn reportEjectability(bool *value) override { *value = false; return kIOReturnSuccess; }
  IOReturn reportMaxValidBlock(UInt64 *value) override { *value = espBlocks ? espBlocks - 1 : 0; return kIOReturnSuccess; }
  IOReturn reportMediaState(bool *present, bool *changed) override {
    if (present) *present = (espBlocks != 0);
    if (changed) *changed = false;
    return kIOReturnSuccess;
  }
  IOReturn reportRemovability(bool *value) override { *value = false; return kIOReturnSuccess; }
  IOReturn reportWriteProtection(bool *value) override { *value = (native_ufs_esp_rw_active() == 0); return kIOReturnSuccess; }
  IOReturn doSynchronizeCache() override {
    if (!ioLock) return kIOReturnNotReady;
    IOLockLock(ioLock);
    const bool ok = native_ufs_esp_sync();
    IOLockUnlock(ioLock);
    return ok ? kIOReturnSuccess : kIOReturnIOError;
  }
  IOReturn doSynchronize(UInt64, UInt64, IOOptionBits) override { return doSynchronizeCache(); }
  IOReturn getWriteCacheState(bool *value) override { *value = false; return kIOReturnSuccess; }
  IOReturn setWriteCacheState(bool) override { return kIOReturnUnsupported; }
  IOReturn doAsyncReadWrite(IOMemoryDescriptor *buffer, UInt64 block, UInt64 count, IOStorageAttributes *,
      IOStorageCompletion *completion) override {
    if (!buffer || !completion || !completion->action || !count || block >= espBlocks || count > espBlocks - block ||
        buffer->getLength() < count * kBlkBytes) return kIOReturnBadArgument;
    const IODirection dir = buffer->getDirection();
    if (dir != kIODirectionIn && dir != kIODirectionOut) return kIOReturnBadArgument;
    const bool isWrite = (dir == kIODirectionOut);
    const int lease = isWrite ? native_ufs_esp_rw_active() : 0;
    if (isWrite && !lease) {
      IOStorage::complete(completion, kIOReturnNotWritable, 0);
      return kIOReturnSuccess;
    }
    if (!ioLock || !bounce) {
      IOStorage::complete(completion, kIOReturnNotReady, 0);
      return kIOReturnSuccess;
    }
    uint64_t done = 0;
    IOReturn rc = kIOReturnSuccess;
    IOLockLock(ioLock);
    while (done < count) {
      const uint32_t take = (count - done > kChunkBlocks) ? kChunkBlocks : uint32_t(count - done);
      const uint32_t bytes = take * kBlkBytes;
      if (isWrite) {
        if (native_ufs_esp_rw_active() != lease) { rc = kIOReturnNotWritable; break; }
        if (buffer->readBytes(done * kBlkBytes, bounce, bytes) != bytes) { rc = kIOReturnIOError; break; }
        const int result = native_ufs_esp_write(block + done, take, bounce, lease);
        if (result != 1) {
          rc = result < 0 ? kIOReturnIOError : kIOReturnNotWritable;
          break;
        }
      } else {
        if (!native_ufs_esp_read(block + done, take, bounce)) { rc = kIOReturnIOError; break; }
        if (buffer->writeBytes(done * kBlkBytes, bounce, bytes) != bytes) { rc = kIOReturnIOError; break; }
      }
      done += take;
    }
    IOLockUnlock(ioLock);
    IOStorage::complete(completion, rc, done * kBlkBytes);
    return kIOReturnSuccess;
  }
};
OSDefineMetaClassAndStructors(EldenEspDisk, IOBlockStorageDevice)

static bool eldenEspLeaseChanged(void) {
  if (EldenEspDisk *d = gEldenEspDisk) return d->notifyMediaChanged();
  return false;
}

extern "C" void y700_publish_esp(void *ramBlock) {
  // Called by the existing board join-power hook, once the store has opened.
  IOService *provider = static_cast<IOService *>(ramBlock)->getProvider();
  Y700EspFacts facts = {};
  if (!provider || native_data_persist_state != 2 || !native_ufs_esp_info(&facts)) return;
  const uint64_t first = facts.first, blocks = facts.count;
  EldenEspDisk *disk = OSTypeAlloc(EldenEspDisk);
  bool attached = false;
  if (disk && disk->init(nullptr) && disk->configure(first, blocks) && (attached = disk->attach(provider)) && disk->start(provider)) {
    markInternalStorage(disk, "UFS");
    disk->setProperty("EldenEspDevice", kOSBooleanTrue);
    disk->setProperty("Content Hint", "EFI");
    disk->setProperty("EldenEspFirstLba", first, 64);
    disk->setProperty("EldenEspBlocks", blocks, 64);
    disk->setProperty("Y700EspProfile", "TB322FC-TM02-v1");
    disk->setProperty("Y700NvramFirstLba", facts.nvram, 64);
    disk->setProperty("Y700NvramBlocks", facts.nvramCount, 64);
    disk->setProperty("Y700MacosFirstLba", facts.macos, 64);
    disk->setProperty("Y700MacosBlocks", facts.macosCount, 64);
    disk->setProperty("Y700DiskBytes", native_ram_block_bytes, 64);
    disk->setProperty("Y700GuardValid", facts.guardValid, 32);
    disk->setProperty("Y700BootAttempts", facts.bootAttempts, 32);
    disk->setProperty("Y700MacosAttempts", facts.macosAttempts, 32);
    // The registered disk holds its initial reference for the boot lifetime.
    gEldenEspDisk = disk;
    native_ufs_esp_set_notify(eldenEspLeaseChanged, &native_data_persist_state);
    disk->registerService();
    IOLog("NativeRamBlock: EldenEspDisk published (macos_esp LBA %llu..%llu, %llu MiB, default RO)\n",
          first, first + blocks - 1, (blocks * 4096ULL) >> 20);
    return;
  }
  if (attached) disk->detach(provider);
  if (disk) disk->release();
}

