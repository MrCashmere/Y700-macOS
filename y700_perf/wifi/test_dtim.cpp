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
static struct { uint32_t psIdleMs; } gArgs;
static Sta gSta;
struct Radio { struct { uint32_t vdevId; } options; };
static Radio gLink;
static uint8_t gL8Out[kStaOutBytes + 64];
static int result;
static std::vector<uint32_t> sent;
static void note(const char *, ...) {}

static int linkSendWmi(Radio &radio, const uint8_t *data, uint32_t n)
{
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
    psTurn();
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
    std::puts("PASS station DTIM, inactivity, mode, busy, all send failures, AWDL, cancel and reassociation");
}
