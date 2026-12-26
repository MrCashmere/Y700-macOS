# SPDX-License-Identifier: BSD-2-Clause-Patent
from overlay import WORK, SRC, HERE, REPO, run, change
from test_ppm import cold, dual

# Exercise the actual codec with the existing wire model, then with separate
# STATUS values and persistent connector events until a completing ACK.
common=REPO/'drivers/common/include'
run('gcc','-std=gnu11','-DMODEL','-Wall','-Werror','-fsanitize=undefined','-I',WORK,'-c',HERE/'dual.c','-o',WORK/'model.o')

def check(name,s):
    path=WORK/(name+'.cpp')
    path.write_text(s)
    run('g++','-std=c++17','-fsanitize=undefined','-I',SRC,'-I',common,path,WORK/'model.o','-o',WORK/name)
    run(WORK/name)

check('cold',cold)
check('dual_model',dual+(HERE/'test_cases.inc').read_text())

# The v4 board overlay accepts connector 2 in addition to connector 1.
# Mirror only that ABI adaptation in the temporary header for this test.
usb=REPO/'drivers/soc/usb'
host=usb/'host/Sm8750UsbHost'
run('python3',usb/'host/board-header.py',REPO/'boards/erhai/board.toml',WORK/'ErhaiUsbHostBoard.h')
contract='Sm8750UsbcContract.h'
(WORK/contract).write_text(change((common/contract).read_text(),'s->connector == 1 &&','(s->connector == 1 || s->connector == 2) &&'))
manager=(usb/'host/tests/host_session.cpp').read_text().split('// A UFP plugged in:')[0]
path=WORK/'port_cycles.cpp'
path.write_text(dual+'\nextern "C" unsigned model_mux(void);\n'+manager+'\n}\n'+(HERE/'session_cases.inc').read_text())
run('g++','-std=c++17','-fsanitize=address,undefined','-fno-sanitize-recover=all',
    '-I',WORK,'-I',HERE,'-I',SRC,'-I',common,'-I',host,'-I',usb/'Sm8750Dwc3','-I',REPO/'drivers/common/smmu',
    path,WORK/'model.o','-o',WORK/'port_cycles')
run(WORK/'port_cycles')
