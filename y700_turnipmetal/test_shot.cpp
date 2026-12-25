// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include "Shot.h"
#include "GopShot.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

struct Target {
    uint32_t flags, base, flagsStride, stride, sourceX, sourceY, sourceWidth, sourceHeight;
};
struct IOSurface {};
static y700frame::Image plane;
static auto y700Image(const IOSurface *) { return plane; }
struct Mapping {
    std::vector<uint8_t> buffer;
    uintptr_t getVirtualAddress() { return uintptr_t(buffer.data()); }
    size_t getLength() { return buffer.size(); }
    unsigned getMapOptions() { return 1; }
};
constexpr unsigned kIOMapCacheMask = 1, kIOMapCopybackCache = 1;
struct Request {
    uint8_t *oldptr;
    size_t oldlen, oldidx, fail;
};
struct Read { Request *req; GopShotHeader header; size_t *pixelBytes; };
static size_t invalidated;
static void invalidateForRead(const uint8_t *, size_t n) { invalidated += n; }
static int SYSCTL_OUT(Request *r, const void *p, size_t n) {
    if (r->oldptr) {
        if (r->oldidx >= r->fail) return EFAULT;
        assert(n <= GOP_SHOT_CHUNK_BYTES && r->oldidx + n <= r->oldlen);
        memcpy(r->oldptr+r->oldidx, p, n);
    }
    r->oldidx += n;
    return 0;
}
static int dump(Read *read, Mapping *map, uint64_t offset, uint32_t stride,
                uint32_t width=1904, uint32_t height=3040) {
    IOSurface s, *surface = &s;
#include "Shot.inc"
    return 99; // existing linear path
}
int main() {
    using namespace y700shot;
    constexpr uint64_t slot = 0x89000000, start = 4096, len = payload + start;
    constexpr uint32_t stride = tagged | pitch;
    const Target t{slot+start,slot+start+meta,128,pitch,0,0,width,height};
    uint64_t off = 0;
    assert(locate(t,slot,len,off) && off == start);
    for (auto field : {&Target::flags,&Target::base,&Target::flagsStride,&Target::stride,
                       &Target::sourceX,&Target::sourceY,&Target::sourceWidth,&Target::sourceHeight}) {
        Target bad=t;
        ++(bad.*field);
        assert(!locate(bad,slot,len,off));
    }
    assert(!locate(t,slot,len-1,off) && !locate(t,UINT64_MAX,len,off));
    assert(gop_shot_access(0,1,0)==ENOENT && gop_shot_access(1,0,0)==EPERM &&
           gop_shot_access(1,1,1)==EPERM && !gop_shot_access(1,1,0));
    plane = y700frame::classify({start,width,height,width*4,4,1,SurfaceCompressionAgx,1,len});
    Mapping map{std::vector<uint8_t>(len, 37)};
    map.buffer[start]=1; map.buffer[start+meta]=2; map.buffer.back()=3;
    Request q{nullptr,0,0,SIZE_MAX};
    size_t count = 0;
    Read r{&q,{},&count};
    assert(!dump(&r,&map,start,stride) && !invalidated && q.oldidx == sizeof(GopShotHeader)+payload);
    std::vector<uint8_t> out(q.oldidx);
    q = {out.data(),out.size(),0,SIZE_MAX};
    assert(dump(&r,nullptr,start,stride)==EINVAL && dump(&r,&map,start,pitch)==ENOTSUP);
    assert(dump(&r,&map,UINT64_MAX,stride)==EINVAL && dump(&r,&map,start,stride,1920)==EINVAL);
    q.oldidx=1;
    assert(dump(&r,&map,start,stride)==ENOMEM);
    q.oldidx=0;
    assert(!dump(&r,&map,start,stride) && count==payload && invalidated==payload && q.oldidx==out.size());
    assert(!memcmp(out.data(),&r.header,sizeof r.header));
    assert(!memcmp(out.data()+sizeof r.header,map.buffer.data()+start,payload));
    assert(y700_raw_valid(&r.header,out.size()) && !y700_raw_valid(&r.header,out.size()-1));
    for (auto field : {&GopShotHeader::width,&GopShotHeader::height,&GopShotHeader::flags,
                       &GopShotHeader::source,&GopShotHeader::version,&GopShotHeader::format}) {
        auto h=r.header;
        ++(h.*field);
        assert(!y700_raw_valid(&h,out.size()));
    }
    q.oldidx=0; q.fail=GOP_SHOT_CHUNK_BYTES;
    assert(dump(&r,&map,start,stride)==EFAULT && count==GOP_SHOT_CHUNK_BYTES);
    map.buffer.pop_back();
    assert(dump(&r,&map,start,stride)==EINVAL);
    plane = {y700frame::Layout::linear};
    assert(dump(&r,&map,start,stride)==EINVAL && dump(&r,&map,start,pitch)==99);
    puts("PASS TM03 root-only panel shot, metadata, pixel bounds, short copy and Metal input");
}
