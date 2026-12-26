// SPDX-License-Identifier: BSD-2-Clause-Patent
// Verify the values seen by the service, including the headers selected
// through quoted includes. thermal.py reads this record in the object and KC.
#pragma once
namespace y700thermal {
using namespace erhai;
using sm8750thermal::adc::connectors;
static_assert(cpuPassive.milliC <= 95000 && gpuPassive.milliC <= 95000 &&
              xoPassive0.milliC <= 65000 && xoPassive1.milliC <= 70000);
static_assert(sizeof(connectors) / sizeof(*connectors) == 2);
// Store the names alongside their channels, without relocated string pointers.
struct Port {
    char name[16], label[20];
    uint32_t gen, role, reg, fullScale, decimation, settleUs;
};
constexpr Port port(const sm8750thermal::adc::ChannelDesc &c) {
    Port p{{}, {}, uint32_t(c.gen), uint32_t(c.role), c.reg, c.fullScale(), c.decimation, c.settleUs};
    for (unsigned i = 0; i < sizeof(p.name) && c.name[i]; ++i) p.name[i] = c.name[i];
    for (unsigned i = 0; i < sizeof(p.label) && c.label[i]; ++i) p.label[i] = c.label[i];
    return p;
}
struct Record { uint32_t board[15]; Port ports[2]; };
static_assert(sizeof(Record) == 180);
__attribute__((used)) static constexpr Record parameters = {
    {0x48543759, 0x314d5245, // Y7THERM1
     cpuPassive.milliC, cpuPassive.hystMilliC, gpuPassive.milliC, gpuPassive.hystMilliC,
     tsensHot.milliC, tsensHot.hystMilliC, criticalMilliC, xoPassive0.milliC, xoPassive0.hystMilliC,
     xoPassive1.milliC, xoPassive1.hystMilliC, xoHot.milliC, xoHot.hystMilliC},
    {port(connectors[0]), port(connectors[1])},
};
}
