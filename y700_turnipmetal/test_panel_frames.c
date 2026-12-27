// SPDX-License-Identifier: BSD-2-Clause-Patent
// The two Y700 personalities share a framebuffer base, but not an IOClass.
// Exercise the original benchmark against both orders without touching the registry.
#define _DARWIN_C_SOURCE 1
#include <CoreFoundation/CoreFoundation.h>
#include <IOKit/IOKitLib.h>
#include <assert.h>
#include <stdint.h>
#include <string.h>

static const char *classes[2], *base;
static int externalFirst, missing, invalid, backwards;
static unsigned reads, releases;

static io_service_t match(mach_port_t port, const char *name) {
    assert(port == kIOMainPortDefault);
    for (int i = 0; i < 2; ++i) {
        const int which = i ^ externalFirst;
        if (missing && !which) continue;
        if (!strcmp(name, classes[which]) || !strcmp(name, base)) return (io_service_t)which + 1;
    }
    return 0;
}
static CFTypeRef property(io_service_t s, CFStringRef key, CFAllocatorRef allocator, IOOptionBits options) {
    assert(s == 1 && CFEqual(key, CFSTR("frames-shown")) && !allocator && !options);
    if (invalid) return CFRetain(CFSTR("not a counter"));
    int64_t value = reads++ ? (backwards ? 1 : 125) : 50;
    return CFNumberCreate(NULL, kCFNumberSInt64Type, &value);
}
static kern_return_t release_service(io_service_t s) {
    assert(s == 1);
    ++releases;
    return KERN_SUCCESS;
}
#define IOServiceMatching(name) (name)
#define IOServiceGetMatchingService match
#define IORegistryEntryCreateCFProperty property
#define IOObjectRelease release_service
#define main bench_main
#include "../y700-macos/userland/bench/erhai-bench.c"
#undef main

int main(int argc, char **argv) {
    assert(argc == 4);
    classes[0] = argv[1];
    classes[1] = argv[2];
    base = argv[3];
    for (externalFirst = 0; externalFirst < 2; ++externalFirst) {
        reads = releases = 0;
        assert(!cmd_frames(0) && reads == 2 && releases == 2);
    }
    externalFirst = 1;
    missing = 1;
    assert(cmd_frames(0));
    missing = 0;
    invalid = 1;
    assert(cmd_frames(0) && releases == 3);
    invalid = 0;
    backwards = 1;
    reads = 0;
    assert(cmd_frames(0) && releases == 5);
    puts("PASS bench counts the Y700 panel in both orders, refuses DP-only, non-numeric and decreasing counters");
}
