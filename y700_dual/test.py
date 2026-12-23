# SPDX-License-Identifier: BSD-2-Clause-Patent
from overlay import WORK, SRC, HERE, REPO, run, change

# Exercise the actual codec with the existing wire model, then with separate
# STATUS values and persistent connector events until a completing ACK.
common=REPO/'drivers/common/include'
run('gcc','-std=gnu11','-DMODEL','-Wall','-Werror','-fsanitize=undefined','-I',WORK,'-c',HERE/'dual.c','-o',WORK/'model.o')

source = (SRC/'tests/contract_init_host.cpp').read_text()
source = source.replace('sm8750_contract_receive(', 'y700_receive(')
source = change(source,'struct ColdPpm {','extern "C" int y700_receive(Sm8750ChargeContract *,uint64_t,const uint8_t *,uint32_t);\nstruct ColdPpm {')
def check(name,s):
    path=WORK/(name+'.cpp')
    path.write_text(s)
    run('g++','-std=c++17','-fsanitize=undefined','-I',SRC,'-I',common,path,WORK/'model.o','-o',WORK/name)
    run(WORK/name)

check('cold',source)
s=source.split('static bool saw(')[0]
s=change(s,'struct ColdPpm {','''struct ColdPpm {
    unsigned event=0, nextEvent=0, statusID=0, acks=0;
    uint32_t flags[3]={0,0,0};
    void plug(unsigned id) { event=id; indication(); }
    void finish() {
        for (unsigned i=0;i<800;i++) {
            if (!pending && c.stage==Sm8750ContractIdle && !event && !c.wanted && !c.notify_pending) break;
            step();
        }
        CHECK(!pending && !event && !c.quarantined && !c.last_error && c.status_valid && !ackErrors);
    }''')
s=change(s,'cci = 1u<<29;', '''if (pending & (1u<<16)) {
                CHECK(event && event==statusID);
                event=nextEvent; nextEvent=0; ++acks;
            }
            cci = 1u<<29;''')
s=change(s,'cci = 1u<<31 | statusLength<<8;', '''statusID=(pending>>16)&127;
            CHECK(statusID==1 || statusID==2);
            statusFlags=flags[statusID];
            pd=(statusID==1 || ((statusFlags>>16)&7)==3) && (statusFlags & (1u<<19)) && !(statusFlags & (1u<<20)) && features;
            cci = 1u<<31 | statusLength<<8;''')
s=change(s,'CHECK(pd && (features&16)', 'CHECK(((pending>>16)&127)==statusID && pd && (features&16)')
s=change(s,'sm8750_contract_put32(out+16, cci);','sm8750_contract_put32(out+16, cci | (event<<1));')
check('dual_model',s+(HERE/'test_cases.inc').read_text())

# The v4 board overlay accepts connector 2 in addition to connector 1.
# Mirror only that ABI adaptation in the temporary header for this test.
usb=REPO/'drivers/soc/usb'
host=usb/'host/Sm8750UsbHost'
run('python3',usb/'host/board-header.py',REPO/'boards/erhai/board.toml',WORK/'ErhaiUsbHostBoard.h')
contract='Sm8750UsbcContract.h'
(WORK/contract).write_text(change((common/contract).read_text(),'s->connector == 1 &&','(s->connector == 1 || s->connector == 2) &&'))
manager=(usb/'host/tests/host_session.cpp').read_text().split('// A UFP plugged in:')[0]
path=WORK/'port_cycles.cpp'
path.write_text(s+'\nextern "C" unsigned model_mux(void);\n'+manager+'\n}\n'+(HERE/'session_cases.inc').read_text())
run('g++','-std=c++17','-fsanitize=address,undefined','-fno-sanitize-recover=all',
    '-I',WORK,'-I',HERE,'-I',SRC,'-I',common,'-I',host,'-I',usb/'Sm8750Dwc3','-I',REPO/'drivers/common/smmu',
    path,WORK/'model.o','-o',WORK/'port_cycles')
run(WORK/'port_cycles')
