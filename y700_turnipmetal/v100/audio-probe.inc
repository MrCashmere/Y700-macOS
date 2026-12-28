// SPDX-License-Identifier: GPL-2.0-only
// Model boundary of actual FC Aw88261.cpp ampsProbe body (GPL-2.0-only,
// awinic/Jimmy Zhang/Weidong Wang), compiled without MMIO/I2C or physical amps.
#include <cassert>
#include <cstdint>
#include <cstdio>
using std::uint8_t;using std::uint32_t;
struct Reg {unsigned read(unsigned){return 1;}};
struct Pin {Reg reg;};
struct I2cModel {
  struct Ops{void *obj;void(*a)(void*,bool);void(*b)(void*,bool);bool(*c)(void*);bool(*d)(void*);void(*e)(void*,unsigned);};
  void configure(Ops,int,int){}
};
struct Bus {Pin sda,scl;I2cModel io;};
static Bus buses[2];
static const unsigned erhai_i2c_pins[4]={1,2,3,4};
static unsigned identified, operations, failAt, restored, burstFinished, offCount, probeReads, softResets, presets;
static constexpr unsigned AW88261_ID_REG=0,AW88261_SOFT_RESET_VALUE=1;
static bool result(){return ++operations!=failAt;}
static bool mapPin(Pin&,unsigned){return result();}
static void line(Pin&,bool){}
static void delayUs(void*,unsigned){}
static bool read(unsigned n,unsigned,unsigned& id){assert(n<6);++probeReads;id=0x2113;return result();}
static bool write(unsigned n,unsigned,unsigned){assert(n<6);++softResets;return result();}
static bool preset(unsigned n){assert(n<6);++presets;return result();}
static void IOSleep(unsigned){}
#define IOLog(...) ((void)0)
static void restore(Pin&){++restored;}
static void finishBurst(){++burstFinished;}
static int ampsOff(void*){assert(identified==6);++offCount;return 0;}
