// SPDX-License-Identifier: BSD-2-Clause-Patent
// Exercise the FC vnode reader with in-memory files and the host SHA-256 implementation.
#include <CommonCrypto/CommonDigest.h>
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include "FirmwareFixture.h"
#include "FcTouchImage.h"

using erhai::firmwarePath;
using erhai::imageSize;
using SHA256_CTX = CC_SHA256_CTX;
#define SHA256_Init CC_SHA256_Init
#define SHA256_Update CC_SHA256_Update
#define SHA256_Final CC_SHA256_Final
#define OSSafeReleaseNULL(p) do { delete (p); (p) = nullptr; } while (0)

static uint8_t digest[CC_SHA256_DIGEST_LENGTH];
static std::vector<uint8_t> fileBytes;
static bool regular = true, failLookup, failAlloc;
static unsigned opens, acquired, putsCount, live, reads, readError;
using vnode_t = std::vector<uint8_t> *;
static constexpr int kIODirectionNone = 0, UIO_READ = 1, UIO_SYSSPACE = 2, kernproc = 3;

struct IOBufferMemoryDescriptor {
    uint8_t bytes[imageSize]{};
    static IOBufferMemoryDescriptor *withCapacity(unsigned n, int direction) {
        assert(n == imageSize && direction == kIODirectionNone);
        if (failAlloc) return nullptr;
        ++live;
        return new IOBufferMemoryDescriptor;
    }
    void *getBytesNoCopy() { return bytes; }
    ~IOBufferMemoryDescriptor() { assert(live); --live; }
};
static int vfs_context_kernel() { return 17; }
static int vfs_context_ucred(int ctx) { assert(ctx == 17); return 23; }
static bool vnode_isreg(vnode_t file) { assert(file == &fileBytes); return regular; }
static int vnode_lookup(const char *path, int flags, vnode_t *out, int ctx) {
    ++opens;
    assert(!strcmp(path, "/Library/Firmware/novatek/nt36536-xn242.bin") && flags == 0 && ctx == 17);
    if (failLookup) return 1;
    *out = &fileBytes;
    ++acquired;
    return 0;
}
static void vnode_put(vnode_t file) { assert(file == &fileBytes); ++putsCount; }
static int vn_rdwr(int operation, vnode_t file, char *bytes, unsigned n, size_t at, int space, int flags,
                   int cred, int *residual, int proc) {
    assert(operation == UIO_READ && file == &fileBytes && space == UIO_SYSSPACE && !flags && cred == 23 && proc == kernproc);
    ++reads;
    assert((reads == 1 && !at && n == imageSize) || (reads == 2 && at == imageSize && n == 1));
    if (reads == readError) return 1;
    const size_t take = std::min(size_t(n), file->size() - std::min(at, file->size()));
    if (take) std::memcpy(bytes, file->data() + at, take);
    *residual = int(n - take);
    return 0;
}
#include "LoadImage.inc"

static void check(bool accept) {
    reads = 0;
    const unsigned before = opens;
    auto *result = loadImage();
    if ((result != nullptr) != accept)
        std::fprintf(stderr, "unexpected load: bytes=%zu, reads=%u, expected=%d\n", fileBytes.size(), reads, accept);
    assert((result != nullptr) == accept && opens == before + 1 && acquired == putsCount);
    if (result) {
        assert(!std::memcmp(result->getBytesNoCopy(), fileBytes.data(), imageSize));
        delete result;
    }
    assert(!live);
}

int main() {
    // Only the fixture uses this synthetic pin. The stage audit checks the exact FC driver digest.
    fileBytes.resize(imageSize);
    fixture::make(fileBytes.data(), false);
    CC_SHA256(fileBytes.data(), imageSize, digest);
    assert(std::memcmp(digest, erhai::digest, sizeof(digest)));
    check(true);
    // Even a structurally legal second layout cannot pass the first file's digest.
    fixture::make(fileBytes.data(), true);
    check(false);
    fixture::make(fileBytes.data(), false);
    // File authenticity and structural admission are independent checks.
    for (unsigned pos : {0x100u, 0x1f4u, 253952u}) {
        fileBytes[pos] ^= 1;
        CC_SHA256(fileBytes.data(), imageSize, digest);
        check(false);
        fileBytes[pos] ^= 1;
    }
    CC_SHA256(fileBytes.data(), imageSize, digest);
    check(true);
    fileBytes.push_back(0);
    check(false);
    fileBytes.pop_back();
    fileBytes[imageSize - 1] ^= 1;
    check(false);
    fileBytes[imageSize - 1] ^= 1;
    fileBytes[0x250] ^= 1;
    check(false);
    fileBytes[0x250] ^= 1;
    for (readError = 1; readError <= 2; ++readError) check(false);
    readError = 0;
    regular = false; check(false); assert(!reads);
    regular = true;
    failLookup = true; check(false); assert(!reads);
    failLookup = false;
    failAlloc = true; check(false); assert(!reads);
    failAlloc = false;
    check(true);
    for (unsigned size : {imageSize - 1, 253952u, 0x250u, 0u}) {
        fileBytes.resize(size);
        check(false);
    }
    std::puts("PASS FC firmware file: pinned contents, exact EOF, short read, corruption and cleanup");
}
