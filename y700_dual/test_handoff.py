#!/usr/bin/env python3
# SPDX-License-Identifier: LicenseRef-MITNC-1.0
"""Fault-inject a Mac still holding ACM transfers while the port mux changes."""
from board import here, usb, edit
import subprocess as sp
import tempfile
from pathlib import Path
src=(usb/'tests/usb_gadget_host.cpp').read_text()
src=edit(src,'struct FakeHal {','''#include "Quiesce.h"
struct FakeHal {
  bool pendingBlocksHalt=false, permanent=false;''')
src=edit(src,'else regs[DSTS] |= DSTS_DEVCTRLHLT;', '''else {
        bool active=false;
        for(unsigned i=2;i<kPhys;++i) active |= eps[i].active;
        if(!permanent && (!pendingBlocksHalt || !active)) regs[DSTS] |= DSTS_DEVCTRLHLT;
      }''')
src=edit(src,'  CHECK(g.sleepDisconnect());','''  h.pendingBlocksHalt=true;
  CHECK(!g.halt(100)); // R1 could not hand over this connection.
  CHECK(!(h.regs[DSTS]&DSTS_DEVCTRLHLT));
  CHECK(y700Quiesce(g));''')
src=edit(src,'  std::printf("sleep cycle:', '''  h.permanent=true;
  CHECK(!y700Quiesce(g)); // permanent fault must still refuse xHCI
  CHECK(!(h.regs[DSTS]&DSTS_DEVCTRLHLT));
  std::printf("sleep cycle:''')
with tempfile.TemporaryDirectory() as tmp:
    f=Path(tmp)/'handoff.cpp'
    f.write_text(src)
    sp.run(['c++','-std=c++20','-Wall','-Wextra','-Werror','-O1','-fsanitize=address,undefined',
            '-fno-sanitize-recover=all','-I',here,'-I',usb,f,'-o',f.with_suffix('')],check=True)
    sp.run([f.with_suffix('')],check=True)
print('PASS active endpoints block R1 halt, R2 releases after drain, stuck hardware stays refused')
