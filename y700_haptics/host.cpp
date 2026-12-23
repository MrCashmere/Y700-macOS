// SPDX-License-Identifier: LicenseRef-MITNC-1.0
// Fake AW86937 pair. No MMIO or native transport linked.
#include <cassert>
#include <initializer_list>
#include <cstdio>
#include <cstring>
#include "Aw86937.h"
using namespace y700aw;
constexpr uint8_t image[] = {
#include "wave.inc"
};
static_assert(valid(image, sizeof(image)));
struct Chip {
    uint8_t reg[256]{};
    uint8_t ram[4096]{};
    unsigned ptr = 0, loaded = 0, checked = 0, starts = 0, stops = 0, resets = 0, writes = 0;
    bool moving = false;
    Chip() { reg[0x57] = 0x93; reg[0x58] = 0x70; }
};
struct Sim {
    Chip chip[2];
    unsigned transactions = 0, fail = 0, corrupt = 0, trip = 0;
    unsigned mask = 3, elapsed = 0, firstGo = 0;
    bool stuck = false;
    unsigned noStart=0, fastDone=0, dropReg=0, closeAt=0;
    bool allowed() const { return !closeAt || transactions < closeAt; }
    void sleep(unsigned ms) { elapsed += ms; }
    void reset(unsigned i) {
        Chip &c = chip[i];
        c.moving = false;
        ++c.resets;
        c.reg[0x45] = 0;
    }
    bool write(unsigned i, uint8_t r, const uint8_t *data, unsigned n) {
        assert(i < 2 && (mask & (1u << i)) && n && n <= 16);
        Chip &c = chip[i];
        assert(word(c.reg+0x57) == 0x9370);
        ++c.writes;
        if (++transactions == fail) return false;
        if (r == 0x42) {
            assert((c.reg[0x45] & 4) && c.ptr >= base && c.ptr+n <= base+payload);
            memcpy(c.ram+c.ptr, data, n);
            c.ptr += n;
            c.loaded += n;
            return true;
        }
        assert(n == 1);
        if (dropReg==r) return true;
        c.reg[r] = *data;
        if (r == 0x41) c.ptr = word(c.reg+0x40);
        if (r == 9) {
            assert(*data == 1);
            if ((c.reg[8] & 3) == 3) {
                ++c.stops;
                c.moving = false;
            } else {
                for (unsigned k=0; k<2; ++k) if (mask & (1u << k)) {
                    const Chip &other = chip[k];
                    assert(other.checked >= payload && !(other.reg[0x45] & 4));
                    assert(other.reg[0x0a] == 4 && !other.reg[0x0b] && !other.reg[0x12]);
                    assert(other.reg[6] == 9 && other.reg[7] == 0x20 && !(other.reg[8] & 7));
                    assert(other.reg[0x4a] == 0xbf && other.reg[0x4b] == 0x32);
                    assert(other.reg[0x46] == 1 && word(other.reg+0x2d) == base);
                }
                if (i && mask == 3) assert(firstGo+1 == transactions);
                if (!i) firstGo = transactions;
                ++c.starts;
                if (fastDone & (1u<<i)) c.reg[2]|=1;
                else c.moving = !(noStart & (1u<<i));
            }
        }
        return true;
    }
    bool read(unsigned i, uint8_t r, uint8_t *data, unsigned n) {
        assert(i < 2 && (mask & (1u << i)) && n && n <= 16);
        Chip &c = chip[i];
        if (++transactions == fail) return false;
        if (r == 0x42) {
            assert((c.reg[0x45] & 4) && c.ptr >= base && c.ptr+n <= base+payload);
            memcpy(data, c.ram+c.ptr, n);
            if (corrupt == i+1) data[n-1] ^= 1;
            c.ptr += n;
            c.checked += n;
            return true;
        }
        memcpy(data, c.reg+r, n);
        if (r == 2 && i+1 == trip && c.moving) *data |= 0x04;
        if (r == 2) c.reg[r]=0;
        if (r == 0x3f && (stuck || c.moving)) *data = 5;
        return true;
    }
    void idle() const {
        for (const auto &c : chip) assert(!c.moving && !(c.reg[0x45] & 4));
    }
};
int main() {
    Sim initial;
    Pair<Sim> controller{initial};
    assert(!controller.play(0, image, size) && !controller.play(4, image, size));
    uint8_t broken[size];
    memcpy(broken,image,size);
    broken[33] ^= 1;
    assert(!controller.play(3, broken, size) && !controller.play(3, image, 1065));
    memcpy(broken,image,size);
    ++broken[17]; --broken[18];
    assert(!controller.play(3, broken, size) && !initial.transactions);
    unsigned transactions = 0;
    for (unsigned mask=1; mask<=3; ++mask) {
        Sim s;
        s.mask = mask;
        Pair<Sim> p{s};
        assert(p.play(mask,image,size));
        assert(s.elapsed == (mask == 3 ? 10 : 9));
        s.idle();
        transactions = s.transactions;
        assert(p.play(mask,image,size));
        s.idle();
        for (unsigned k=0; k<2; ++k) {
            const Chip &c = s.chip[k];
            if (!(mask & (1u<<k))) assert(!c.writes);
            else assert(c.loaded == payload && c.starts == 2 && c.stops == 4);
        }
        if (mask == 3) {
            s.chip[1].ram[word(image+17)] ^= 1;
            assert(!p.play(mask,image,size));
            s.idle();
            assert(!p.warm && s.chip[0].starts == 2 && s.chip[1].starts == 2);
            assert(p.play(mask,image,size));
            s.idle();
            assert(s.chip[1].loaded == 2*payload);
        }
    }
    for (unsigned k=0; k<2; ++k) {
        Sim wrong;
        wrong.chip[k].reg[0x58] = 0x80;
        assert(!Pair<Sim>{wrong}.play(3,image,size));
        assert(!wrong.chip[0].writes && !wrong.chip[1].writes && !wrong.chip[0].starts && !wrong.chip[1].starts);
        Sim corrupt;
        corrupt.corrupt = k+1;
        assert(!Pair<Sim>{corrupt}.play(3,image,size));
        assert(!corrupt.chip[0].starts && !corrupt.chip[1].starts);
        corrupt.idle();
        Sim fault;
        fault.trip = k+1;
        Pair<Sim> p{fault};
        assert(!p.play(3,image,size) && p.fault == 4u << (k*8));
        fault.idle();
    }
    for (unsigned side=1;side<=3;++side) {
        Sim silent;
        silent.noStart=side;
        silent.chip[0].reg[2]=silent.chip[1].reg[2]=1; // old DONE must be consumed
        Pair<Sim> p{silent};
        assert(!p.play(3,image,size) && p.observed==(3u^side));
        silent.idle();
        silent.noStart=0; silent.fastDone=side;
        assert(p.play(3,image,size) && p.observed==3);
        silent.idle();
        memset(silent.chip[1].ram,0,sizeof silent.chip[1].ram);
        const auto loaded=silent.chip[1].loaded;
        assert(p.play(3,image,size) && silent.chip[1].loaded==loaded+payload);
        silent.idle();
    }
    for(unsigned reg : {0x4au, 0x4bu, 0x46u, 0x2du}) {
        Sim ignored; ignored.dropReg=reg;
        assert(!Pair<Sim>{ignored}.play(3,image,size));
        assert(!ignored.chip[0].starts && !ignored.chip[1].starts);
        ignored.idle();
    }
    Sim lid;
    lid.closeAt=initial.transactions+40;
    assert(!Pair<Sim>{lid}.play(3,image,size));
    assert(!lid.chip[0].starts && !lid.chip[1].starts);
    lid.idle();
    Sim closing;
    Pair<Sim> c{closing};
    assert(c.play(3,image,size));
    Sim second;
    second.closeAt=closing.firstGo;
    assert(!Pair<Sim>{second}.play(3,image,size));
    assert(second.chip[0].starts==1 && !second.chip[1].starts);
    second.idle();
    puts("PASS AW86937 ignored GO, short DONE, wake SRAM reload, readback and lid cancellation");
    Sim stuck;
    stuck.stuck = true;
    assert(!Pair<Sim>{stuck}.play(3,image,size) && stuck.chip[0].resets);
    stuck.idle();
    for (unsigned f=1; f<=transactions; ++f) {
        Sim s;
        s.fail = f;
        assert(!Pair<Sim>{s}.play(3,image,size));
        s.idle();
    }
    printf("PASS Y700 AW86937 L/R/pair, standby, guarded GO, RAM verify, faults and all %u cold-path transaction errors\n",transactions);
}
