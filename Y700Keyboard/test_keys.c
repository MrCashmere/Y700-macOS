// SPDX-License-Identifier: MIT
#include "keys.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

int main(void) {
    const unsigned abc[] = {0,11,8,2,14,3,5,4,34,38,40,37,46,45,31,35,12,15,1,17,32,9,13,7,16,6};
    int seen[26]={0},total=0,shift=0;
    for(unsigned i=0;i<5;i++) {
        double width=0;
        for(unsigned j=0;rows[i][j].base;j++) {
            const Key k=rows[i][j];
            width+=k.units;
            assert(k.units>=1 && (k.code<128 || (k.code>=SHIFT && k.code<=LANG)));
            if(k.code==SHIFT)shift++;
            if(strlen(k.base)==1 && *k.base>='A' && *k.base<='Z') {
                int n=*k.base-'A';
                assert(k.code==abc[n]);seen[n]++;
            }
            total++;
        }
        assert(width>=14.7 && width<=15.01);
    }
    for(int i=0;i<26;i++)assert(seen[i]==1);
    assert(shift==2 && total==63);
    puts("PASS: 63 keys, 5 rows, 26 letter keycodes, both shift keys");
}
