// Host-built macOS arm64 helper to inspect CoreGraphics display modes & test refresh switching.
#include <CoreGraphics/CoreGraphics.h>
#include <CoreFoundation/CoreFoundation.h>
#include <stdio.h>
#include <stdlib.h>

int main(int argc, char **argv) {
    CGDirectDisplayID d = CGMainDisplayID();
    CGDisplayModeRef cur = CGDisplayCopyDisplayMode(d);
    if (cur) {
        printf("CURRENT: %zux%zu (px %zux%zu) @ %.2f Hz ioID=%d flags=0x%x\n",
               CGDisplayModeGetWidth(cur), CGDisplayModeGetHeight(cur),
               CGDisplayModeGetPixelWidth(cur), CGDisplayModeGetPixelHeight(cur),
               CGDisplayModeGetRefreshRate(cur),
               (int)CGDisplayModeGetIODisplayModeID(cur),
               (unsigned)CGDisplayModeGetIOFlags(cur));
        CGDisplayModeRelease(cur);
    }
    const void *keys[] = { kCGDisplayShowDuplicateLowResolutionModes };
    const void *vals[] = { kCFBooleanTrue };
    CFDictionaryRef opts = CFDictionaryCreate(NULL, keys, vals, 1,
                                              &kCFTypeDictionaryKeyCallBacks,
                                              &kCFTypeDictionaryValueCallBacks);
    CFArrayRef modes = CGDisplayCopyAllDisplayModes(d, opts);
    if (opts) CFRelease(opts);
    if (!modes) { printf("NO MODES\n"); return 1; }
    CFIndex n = CFArrayGetCount(modes);
    printf("TOTAL MODES: %ld\n", (long)n);

    double targetHz = argc >= 2 ? atof(argv[1]) : 0.0;
    CGDisplayModeRef match = NULL;
    CGDisplayModeRef cur2 = CGDisplayCopyDisplayMode(d);
    size_t curW = cur2 ? CGDisplayModeGetWidth(cur2) : 0;
    size_t curH = cur2 ? CGDisplayModeGetHeight(cur2) : 0;
    size_t curPW = cur2 ? CGDisplayModeGetPixelWidth(cur2) : 0;
    size_t curPH = cur2 ? CGDisplayModeGetPixelHeight(cur2) : 0;
    if (cur2) CGDisplayModeRelease(cur2);

    for (CFIndex i = 0; i < n; ++i) {
        CGDisplayModeRef m = (CGDisplayModeRef)CFArrayGetValueAtIndex(modes, i);
        size_t w = CGDisplayModeGetWidth(m), h = CGDisplayModeGetHeight(m);
        size_t pw = CGDisplayModeGetPixelWidth(m), ph = CGDisplayModeGetPixelHeight(m);
        double hz = CGDisplayModeGetRefreshRate(m);
        int ioid = (int)CGDisplayModeGetIODisplayModeID(m);
        unsigned flags = (unsigned)CGDisplayModeGetIOFlags(m);
        if (w == curW && h == curH && pw == curPW && ph == curPH) {
            printf("  [CUR-RES] %zux%zu (px %zux%zu) @ %.2f Hz ioID=%d flags=0x%x\n",
                   w, h, pw, ph, hz, ioid, flags);
            if (targetHz > 0.0 && hz > targetHz - 1.0 && hz < targetHz + 1.0 && !match) match = m;
        }
    }

    double seen[32];
    int sc = 0;
    for (CFIndex i = 0; i < n; ++i) {
        CGDisplayModeRef m = (CGDisplayModeRef)CFArrayGetValueAtIndex(modes, i);
        double hz = CGDisplayModeGetRefreshRate(m);
        int dup = 0;
        for (int j = 0; j < sc; ++j) if (seen[j] == hz) dup = 1;
        if (!dup && sc < 32) seen[sc++] = hz;
    }
    printf("DISTINCT RATES (%d):", sc);
    for (int j = 0; j < sc; ++j) printf(" %.2f", seen[j]);
    printf("\n");

    if (targetHz > 0.0) {
        if (!match) { printf("NO MATCH FOR %.2f Hz\n", targetHz); CFRelease(modes); return 2; }
        CGDisplayConfigRef cfg = NULL;
        CGError e1 = CGBeginDisplayConfiguration(&cfg);
        CGError e2 = CGConfigureDisplayWithDisplayMode(cfg, d, match, NULL);
        CGError e3 = CGCompleteDisplayConfiguration(cfg, kCGConfigureForSession);
        printf("SWITCH %.2f Hz -> begin=%d cfg=%d complete=%d\n", targetHz, (int)e1, (int)e2, (int)e3);
    }
    CFRelease(modes);
    return 0;
}
