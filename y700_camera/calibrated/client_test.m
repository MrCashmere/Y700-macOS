// SPDX-License-Identifier: BSD-2-Clause-Patent
// Exercise the staged Objective-C application/CLI client with no IOKit service.
#import "CameraClient.h"
#include <ErhaiCameraEepromCal.h>
#include <assert.h>
#include <stdio.h>

static uint8_t raw[64 * 64 * 5 / 4];
static struct {
    unsigned sensor, waits, releases, reads, sets, stops, dac, ack;
    int absent, timeout, noCalibration, oldDriver, mapError, rejectFocus;
} wire;

static void put16(uint8_t *p, uint16_t v) { p[0] = v >> 8; p[1] = (uint8_t)v; }
static kern_return_t property(CFStringRef key, CFTypeRef value) {
    assert(CFEqual(key, CFSTR("Y700LiveCalibration")) && CFEqual(value, (__bridge CFNumberRef)@(1)));
    return wire.oldDriver ? kIOReturnBadArgument : KERN_SUCCESS;
}
static kern_return_t mapping(mach_vm_address_t *addr, mach_vm_size_t *length) {
    if (wire.mapError) return kIOReturnNoMemory;
    *addr = (uintptr_t)raw;
    *length = sizeof raw;
    return KERN_SUCCESS;
}
static kern_return_t method(io_connect_t c, unsigned sel, const void *in, size_t n, void *out, size_t *size) {
    assert(c == 7);
    switch (sel) {
    case kSm8750CameraLiveStart: {
        assert(n == sizeof(Sm8750CameraLiveStartArgs));
        const Sm8750CameraLiveStartArgs *a = in;
        assert(a->version == 2 && (a->sensor == 1 || a->sensor == 2));
        wire.sensor = a->sensor;
        return KERN_SUCCESS;
    }
    case kSm8750CameraLiveWait: {
        Sm8750CameraLiveFrame *f = out;
        assert(!n && *size == sizeof *f && wire.waits == wire.releases);
        *f = (Sm8750CameraLiveFrame){.version=2, .sensor=wire.sensor, .width=64, .height=64, .stride=80,
            .bayer=wire.sensor == 1 ? 1 : 0, .black=64, .bytes=sizeof raw, .sequence=++wire.waits};
        return KERN_SUCCESS;
    }
    case kSm8750CameraLiveRelease: {
        const Sm8750CameraLiveReleaseArgs *a = in;
        assert(n == sizeof *a && a->version == 2 && !a->slot && a->sequence == wire.waits);
        ++wire.releases;
        return KERN_SUCCESS;
    }
    case kSm8750CameraReadEeprom: {
        const Sm8750CameraEepromReadArgs *a = in;
        Sm8750CameraEepromReadReply *r = out;
        assert(!wire.oldDriver && n == sizeof *a && *size == sizeof *r && a->sensor == wire.sensor);
        ++wire.reads;
        if (wire.noCalibration) return kIOReturnNotReady;
        unsigned total = wire.sensor == 1 ? kY700RearCalBytes : kY700FrontCalBytes;
        assert(a->offset + a->length <= total && a->length <= sizeof r->data);
        *r = (Sm8750CameraEepromReadReply){.version=2, .sensor=wire.sensor, .i2cAddr=0x50,
            .totalBytes=total, .offset=a->offset, .length=a->length, .endEnable=kY700RailsActive};
        if (wire.sensor == 1) {
            uint8_t *p = r->data;
            p[0] = 1;
            put16(p + 0x25, erhaiCalCrc16Buypass(p, 0x25));
            put16(p + 0x27, 100); put16(p + 0x29, 750 << 6);
            put16(p + 0x2b, 9000); put16(p + 0x2d, 450 << 6);
            put16(p + 0x3f, erhaiCalCrc16Buypass(p + 0x27, 24));
        }
        return KERN_SUCCESS;
    }
    case kSm8750CameraLiveFocusInfo: {
        Sm8750CameraFocusInfo *i = out;
        assert(!wire.oldDriver && wire.sensor == 1 && !n && *size == sizeof *i);
        *i = (Sm8750CameraFocusInfo){.version=2, .supported=!wire.absent, .enabled=!wire.absent,
            .curDac=wire.dac, .targetDac=wire.dac, .maxDac=1023, .moveCount=wire.ack};
        return KERN_SUCCESS;
    }
    case kSm8750CameraLiveSetFocus: {
        const Sm8750CameraFocusSetArgs *a = in;
        assert(!wire.oldDriver && wire.sensor == 1 && n == sizeof *a && a->dac <= 1023);
        ++wire.sets;
        if (wire.rejectFocus) return kIOReturnIOError;
        wire.dac = a->dac;
        return KERN_SUCCESS;
    }
    case kSm8750CameraLiveStop: {
        Sm8750CameraLiveStatus *st = out;
        assert(!n && *size == sizeof *st && wire.waits == wire.releases);
        ++wire.stops;
        if (wire.timeout) return kIOReturnTimeout;
        *st = (Sm8750CameraLiveStatus){.version=2, .sensor=wire.sensor,
            .cleanOff=1, .state=kSm8750CameraStopped};
        return KERN_SUCCESS;
    }
    default: abort();
    }
}

#define IOServiceGetMatchingService(...) ((io_service_t)1)
#define IOServiceOpen(s, task, type, conn) (*(conn) = 7, KERN_SUCCESS)
#define IOObjectRelease(...) ((void)0)
#define IOConnectSetCFProperty(c, k, v) property(k, v)
#define IOConnectMapMemory64(c, type, task, a, n, flags) mapping(a, n)
#define IOConnectCallStructMethod method
#define IOConnectUnmapMemory64(...) ((void)0)
#define IOServiceClose(...) ((void)0)
#import "CameraClient.m"

int main(void) { @autoreleasepool {
    for (unsigned i=0; i<sizeof raw; i+=5) memset(raw+i, (i/5)&1 ? 190 : 60, 4);
    CameraClient *client = [CameraClient new];
    Sm8750CameraLiveStatus status;
    int errors = 0;
    for (unsigned scenario=0; scenario<9; ++scenario) {
        memset(&wire, 0, sizeof wire);
        wire.noCalibration = scenario == 2;
        wire.absent = scenario == 3;
        wire.rejectFocus = scenario == 4;
        wire.oldDriver = scenario == 5;
        wire.mapError = scenario == 6 || scenario == 8;
        wire.timeout = scenario >= 7;
        assert([client open]);
        unsigned sensor = scenario == 1 ? 2 : 1;
        assert([client start:sensor] == !wire.mapError);
        if (!wire.mapError) {
            assert([client frame]);
            assert(![client start:sensor] && client.lastError == kIOReturnBusy);
            if (scenario == 0) {
                assert(wire.sets == 1 && wire.dac == 390);
                wire.ack = 1;
                // The ring may hold three frames when the worker acknowledges
                // the move, before publishing the fourth pre-move exposure.
                // The fifth and sixth frames are still settling.
                for (int i=0; i<6; ++i) assert([client frame]);
                if (wire.sets != 1) { puts("FAIL scored a lens settling frame"); ++errors; }
                assert([client frame] && wire.sets == 2);
            } else if (wire.noCalibration) {
                assert(wire.sets == 1 && wire.dac == 320);
            } else if (wire.rejectFocus) {
                for (int i=0; i<8; ++i) assert([client frame]);
                assert(wire.sets == 1);
            } else if (sensor == 2 || wire.absent || wire.oldDriver) assert(!wire.sets);
            assert(wire.reads == (wire.oldDriver ? 0u : sensor == 2 ? 2u : 1u));
        }
        assert([client finish:&status] == !wire.timeout);
        if (wire.timeout && [client finish:&status]) { puts("FAIL unsafe stop became safe on duplicate finish"); ++errors; }
        if (wire.timeout && wire.mapError && ([client start:sensor] || client.lastError != kIOReturnTimeout)) {
            puts("FAIL retry discarded unsafe stop");
            return 1;
        }
        [client close];
        assert(wire.stops == 1 && wire.releases == wire.waits);
    }
    if (!errors) puts("PASS staged CameraClient: AF backlog, restart, calibration switch, old driver and teardown");
    return errors != 0;
} }
