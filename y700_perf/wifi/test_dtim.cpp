// SPDX-License-Identifier: BSD-2-Clause-Patent
// Exercise the driver's own psTurn and the real WMI builders against a scripted transport.
#include "WifiProfile.h"
#include "WifiSta.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>

using namespace sm8750wifi;
enum class AwdlState { Off, Active };
struct Bridge { AwdlState state; };
static Bridge bridge{AwdlState::Active};
static Bridge *gAwdlBridge;
static volatile uint32_t gPsWanted;
static struct { uint32_t generation; } gNetLink;
static struct { uint32_t psIdleMs, level, l8status; } gArgs;
static Sta gSta;
struct Radio { struct { uint32_t vdevId; } options; };
static Radio gLink;
static uint8_t gL8Out[kStaOutBytes + 64];
static int result;
static bool stopDuringRequests;
static unsigned txStops, sends, follows;
static struct {
    bool on, live, txUp;
    uint32_t saeArmedGeneration;
    uint64_t associatedAt, nextPointers, lastStatus, nextCounters;
    struct { unsigned length; void clear() { length = 0; } } earlyEap;
} gL8;
static struct DataPath { struct { unsigned relRecorded; } st; } gDp;
static unsigned gSaeRelayDrained, gLevel7Owner;
static bool gRelRecordsLogged;
static void stackMark() {}
static void reportStack(const char *) {}
static void level8Selection() {}
static void level8Follow(uint64_t) { ++follows; }
static void level8PushEnterprisePmk() {}
static void level8Requests(uint64_t) { if (stopDuringRequests) gSta.authorized = false; }
static void awdlTurn(unsigned, uint64_t) {}
static bool level8Transmit() { return true; }
static void level8Pointers(uint64_t, const char *) { assert(false); }
static void level8Releases(const char *, bool) { assert(false); }
static void level8Status(uint64_t, const char *) { assert(false); }
static void level8AskCounters() { assert(false); }
static void dpTxStop(DataPath &) {
    assert(!gL8.live && !gL8.txUp);
    ++txStops;
}
static std::vector<uint32_t> sent;
static void note(const char *, ...) {}

static int linkSendWmi(Radio &radio, const uint8_t *data, uint32_t n)
{
    ++sends;
    assert(&radio == &gLink && sent.empty() && n && !(n % 4));
    for (unsigned i = 0; i < n; i += 4)
        sent.push_back(data[i] | uint32_t(data[i+1]) << 8 | uint32_t(data[i+2]) << 16 | uint32_t(data[i+3]) << 24);
    return result;
}

#include "ps_turn.inc"

enum Command { Policy, Idle, On, Off, None };
static void turn(Command command, int rc = 1)
{
    sent.clear();
    result = rc;
    follows = 0;
    const bool dispatched = gArgs.level >= 8 && gL8.on;
    assert(worker(100) == dispatched);
    assert(follows == (dispatched ? 2u : 0u));
    const auto id = gLink.options.vdevId;
    std::vector<uint32_t> expected;
    switch (command) {
    case Policy: expected = {0x5008, 0x005f000c, id, 0x47, 3}; break;
    case Idle: expected = {0x9002, 0x006d000c, id, 3, gArgs.psIdleMs}; break;
    case On: case Off: expected = {0x9001, 0x006c0008, id, command == On ? 1u : 0u}; break;
    case None: break;
    }
    if (sent != expected) {
        std::fprintf(stderr, "expected command %u, observed", unsigned(command));
        for (auto word : sent) std::fprintf(stderr, " %08x", word);
        std::fprintf(stderr, "\n");
    }
    assert(sent == expected);
}

static void start()
{
    gPs = {};
    gL8 = {};
    gL8.live = gL8.txUp = gL8.on = true;
    gL8.nextCounters = UINT64_MAX;
    gArgs.level = 8;
    gSta.authorized = true;
    gNetLink.generation = 11;
    gSta.options.flags = kStaFlagsDefault;
    gLink.options.vdevId = 7;
    gArgs.psIdleMs = 317;
    gAwdlBridge = nullptr;
    gPsWanted = 1;
}

int main()
{
    start();
    for (auto command : {Policy, Idle, On}) {
        turn(command, 0);
        assert(!gPs.applied && !gPs.changes);
        turn(command);
    }
    turn(None);
    assert(gPs.applied && gPs.changes == 1);
    gAwdlBridge = &bridge;
    turn(Off, 0);
    assert(gPs.applied && gPs.changes == 1);
    turn(Off, -1);
    turn(None);
    assert(gPs.applied && gPs.changes == 1);
    gAwdlBridge = nullptr;
    turn(None);
    gPsWanted = 0;
    turn(Off);
    turn(None);
    assert(!gPs.applied && gPs.changes == 2);

    const Command steps[] = {Policy, Idle, On};
    for (int i = 0; i < 3; ++i) {
        start();
        for (int j = 0; j < i; ++j) turn(steps[j]);
        turn(steps[i], -1);
        turn(None);
        assert(!gPs.step && !gPs.applied && !gPs.changes);
        gPsWanted = 0;
        turn(None);
        gPsWanted = 1;
        turn(Policy);
        turn(Idle);
        turn(On);
        assert(gPs.applied && gPs.changes == 1);
        ++gNetLink.generation;
        ++gLink.options.vdevId;
        turn(Policy);
        assert(!gPs.applied && gPs.changes == 1);
        turn(Idle, -1);
        ++gNetLink.generation;
        turn(Policy);
    }

    for (int i = 0; i < 3; ++i) {
        for (bool awdl : {false, true}) {
            start();
            for (int j = 0; j < i; ++j) turn(steps[j]);
            turn(steps[i], 0);
            if (awdl) gAwdlBridge = &bridge;
            else gPsWanted = 0;
            turn(None);
            assert(!gPs.step && !gPs.applied && !gPs.changes);
            gAwdlBridge = nullptr;
            gPsWanted = 1;
            turn(Policy);
            turn(Idle);
            ++gNetLink.generation;
            gLink.options.vdevId = 0;
            turn(Policy);
            turn(Idle);
            turn(On);
            gPsWanted = 0;
            turn(Off);
            assert(!gPs.applied && gPs.changes == 2);
        }
    }
    start();
    turn(Policy);
    assert(!std::strcmp(gPs.queued(), "off"));
    turn(Idle);
    turn(On);
    assert(!std::strcmp(gPs.queued(), "on"));
    ++gNetLink.generation; // status can run before the new port is authorized
    assert(!std::strcmp(gPs.queued(), "unknown"));
    gSta.options.flags &= ~kStaFlagParams;
    gPsWanted = 0;
    turn(None);
    assert(!std::strcmp(gPs.queued(), "unknown"));
    gPsWanted = 1;
    turn(Policy);
    turn(Idle);
    turn(On);
    assert(!std::strcmp(gPs.queued(), "on"));
    for (int stop = 0; stop < 3; ++stop) {
        start();
        gArgs.level = 7;
        turn(None);
        gArgs.level = 8;
        gL8.on = false;
        turn(None);
        gL8.on = true;
        gL8.live = false;
        turn(None);
        gL8.live = true;
        gSta.authorized = false;
        turn(None);
        gSta.authorized = true;
        for (int j = 0; j < stop; ++j) turn(steps[j]);
        turn(steps[stop], 0);
        const unsigned before = sends, stopped = txStops;
        stopDuringRequests = true;
        turn(None);
        stopDuringRequests = false;
        assert(!gSta.authorized && sends == before);
        gSta.authorized = true;
        endStation();
        assert(txStops == stopped + 1 && !gL8.live && !gL8.txUp);
        turn(None);
        assert(sends == before);
        gNetLink.generation = staAssociationGeneration(0, gNetLink.generation);
        gL8.live = gL8.txUp = true;
        turn(Policy);
        turn(Idle);
        turn(On);
    }
    std::puts("PASS worker level, authorization withdrawal, TX stop and next association");
    std::puts("PASS station DTIM, inactivity, mode, busy, all send failures, AWDL, cancel and reassociation");
}
