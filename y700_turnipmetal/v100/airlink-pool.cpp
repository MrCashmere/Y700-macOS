// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Run the staged Skywalk TX override on host storage. No system network service.
#include <cassert>
#include <cstdint>
#include <cstdio>

using IOReturn = int;
constexpr IOReturn kIOReturnSuccess = 0;
struct OSObject {};
struct IOSkywalkPacket { bool prepared = false; };
struct PoolOptions {};
static int allocation, preparation;
static unsigned acquired, released, prepared;
static IOSkywalkPacket storage;

class IOSkywalkPacketBufferPool {
public:
    virtual ~IOSkywalkPacketBufferPool() = default;
    bool initWithName(const char *, OSObject *, uint32_t, const PoolOptions *) { return true; }
    void release() { delete this; }
    virtual IOReturn allocatePacket(IOSkywalkPacket **p, uint32_t options) {
        assert(options == 7 && *p == nullptr);
        if (allocation) return allocation;
        ++acquired;
        storage.prepared = false;
        *p = &storage;
        return kIOReturnSuccess;
    }
    void deallocatePacket(IOSkywalkPacket *p) {
        assert(p == &storage && released < acquired);
        ++released;
    }
};
static IOReturn skywalkPreparePacket(IOSkywalkPacket *p, void *queue, uint32_t direction, uint32_t options) {
    assert(p == &storage && !p->prepared && queue == nullptr && direction == 1 && !options);
    ++prepared;
    p->prepared = !preparation;
    return preparation;
}
#define OSDeclareDefaultStructors(klass)
#include "airlink-pool.inc"

int main() {
    PoolOptions options;
    OSObject owner;
    IOSkywalkPacketBufferPool *pool = Sm8750SkywalkPacketPool::withName("fc", &owner, 1, &options);
    assert(pool);
    for (int round = 0; round < 16; ++round) {
        IOSkywalkPacket *packet = nullptr;
        const unsigned prior = prepared;
        allocation = 17;
        assert(pool->allocatePacket(&packet, 7) == 17 && !packet && prepared == prior && acquired == released);
        allocation = 0;
        preparation = 23;
        assert(pool->allocatePacket(&packet, 7) == 23 && !packet && prepared == prior+1 && acquired == released);
        preparation = 0;
        assert(!pool->allocatePacket(&packet, 7) && packet && packet->prepared && prepared == prior+2);
        assert(acquired == released+1);
        pool->deallocatePacket(packet);
    }
    pool->release();
    assert(acquired == 32 && released == acquired && prepared == acquired);
    std::puts("PASS actual AirLink pool: allocation error, prepare rollback, delivery and balanced ownership");
}
