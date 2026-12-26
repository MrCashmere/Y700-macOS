// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Use the staged client and a synthetic two-call reader. Never query a display.
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "Pixels.h"

static size_t requested, actual;
static unsigned calls, decodes, live;
static int fail, probe, decode;
static bool oom;
static GopShotHeader reply;
static void *allocate(size_t n) {
    if (oom) return NULL;
    void *p=malloc(n);
    assert(p && !live);
    ++live;
    return p;
}
static void release(void *p) {
    if (p) { assert(live); --live; }
    free(p);
}
static int fetch(const char *key, void *dst, size_t *n, void *write, size_t bytes) {
    assert(!strcmp(key,GOP_SHOT_SYSCTL) && !write && !bytes);
    ++calls;
    if (!dst) {
        assert(calls==1 && !live);
        *n=requested;
        errno=probe;
        return probe ? -1 : 0;
    }
    assert(calls==2 && live==1 && *n==requested && *n>sizeof reply);
    memcpy(dst,&reply,sizeof reply);
    *n=actual;
    errno=fail;
    return fail ? -1 : 0;
}
static int gop_shot_decompress(const GopShotHeader *raw, size_t bytes,
                               GopShotHeader **plain, size_t *result) {
    ++decodes;
    assert(raw->format==GOP_SHOT_UBWC && bytes==actual && bytes<=requested && !*plain);
    *result=0;
    return decode;
}
#define sysctlbyname fetch
#define malloc allocate
#define free release
#include "ReadFrame.inc"
#undef free
#undef malloc
#undef sysctlbyname

static void check(int expected, unsigned attempts) {
    GopShotHeader *frame=&reply;
    GopShotLayout layout=GOP_SHOT_LAYOUT_AUTO;
    bool allocationFailed=false;
    calls=0;
    assert(read_frame(&frame,GOP_SHOT_LAYOUT_AUTO,&layout,&allocationFailed)==expected);
    assert(calls==attempts && allocationFailed==oom);
    if (expected) assert(!frame && !live);
    else {
        assert(frame && live==1 && layout==GOP_SHOT_LAYOUT_BGRA8);
        release(frame);
    }
}
int main(void) {
    _Static_assert(sizeof(GopShotHeader)==24,"unexpected public header");
    requested=actual=sizeof reply+4;
    reply=(GopShotHeader){GOP_SHOT_VERSION,1,1,GOP_SHOT_BGRA8,GOP_SHOT_FLIP,0};
    check(0,2);
    probe=ENOENT; check(ENOENT,1); probe=0;
    oom=true; check(ENOMEM,1); oom=false;
    fail=EBUSY; check(EBUSY,2); fail=ENOMEM; check(ENOMEM,2); fail=0;
    actual=sizeof reply; check(EPROTO,2);
    actual=sizeof reply+3; check(EPROTO,2);
    requested=0; check(EPROTO,1);
    requested=sizeof reply; check(EPROTO,1);
    requested=GOP_SHOT_MAX_BYTES+1; check(EPROTO,1);
    reply=(GopShotHeader){GOP_SHOT_VERSION,GOP_SHOT_WIDTH,GOP_SHOT_HEIGHT,GOP_SHOT_UBWC,GOP_SHOT_FLIP,0};
    requested=sizeof reply+4;
    actual=sizeof reply+GOP_SHOT_PAYLOAD;
    decode=EIO; check(EPROTO,2); assert(!decodes);
    requested=actual;
    check(EIO,2); assert(decodes==1);
    puts("PASS shot probe, short read, replacement, busy, decode failure and cleanup");
}
