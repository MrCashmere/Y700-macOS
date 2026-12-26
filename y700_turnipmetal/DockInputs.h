// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

// One publisher per bit. A missing role observation does not return xHCI.
enum : unsigned { DockRole=1, DockLoan=2, DockDisplay=4 };
extern "C" void y700_dock_activity(unsigned source, bool active, unsigned report=0);
extern "C" unsigned y700_dock_users(unsigned *retired=nullptr);
extern "C" void y700_dock_listen(void (*notify)());
