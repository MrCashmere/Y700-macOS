// SPDX-License-Identifier: LicenseRef-MITNC-1.0
#include <atomic>
#include <cassert>
#include <thread>
#include <mutex>
#include <cstdio>
int main() {
    uint32_t d=0,e=0,again=0; NativeOwner dec; NativeEncOwner enc;
    assert(!gSessions.acquire(&d) && !gSessions.acquire(&e) && d!=e);
    int di=gSessions.index(d), ei=gSessions.index(e); assert(di!=ei && di>=0 && ei>=0);
    gDecoders[di]=&dec;gEncoders[ei]=&enc;assert(gSessions.start(d) && gSessions.start(e));
    assert(!encoder(d) && !decoder(e) && !decoder(0) && !encoder(0));
    // Identical token and index on different owners may both be valid; never
    // globally deduplicate a token. Two readers compete on each owner under
    // the same lock discipline as the target's CoreHold.
    dec.outputCount=enc.outCount=1; dec.outputs[0].token=enc.outputs[0].token=17;
    std::atomic<unsigned> decReceipts{},encReceipts{};std::mutex core;
    auto read=[&] {
        for(unsigned n=0;n<2;n++){std::lock_guard<std::mutex> hold(core);
            NativeOwner::OutputFrame f{};EncOutput b{};
            if(decoder(d)->popOutput(f)){assert(f.token==17);++decReceipts;}
            if(encoder(e)->popOutput(b)){assert(b.token==17);++encReceipts;}}
    };
    std::thread a(read),b(read);a.join();b.join();
    assert(decReceipts==1 && encReceipts==1 && !dec.outputCount && !enc.outCount);
    assert(gSessions.closing(d,false)>=0);gSessions.closed(d,false);gDecoders[di]=nullptr;
    assert(!gSessions.acquire(&again) && again!=d && gSessions.index(again)==di);
    assert(!decoder(d) && encoder(e)==&enc && !encoder(again));
    puts("PASS two VPU sessions, identical per-owner tokens, concurrent locked readers, one receipt each, stale ID after slot reuse");
}
