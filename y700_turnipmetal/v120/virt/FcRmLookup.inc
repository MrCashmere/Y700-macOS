// SPDX-License-Identifier: LicenseRef-MITNC-1.1
// Compiled with S120's bounded, standalone FDT token reader. This is an FC opt-in
// source overlay, not permission to start the service on a physical device.
int fc_live_rm(const void *fdt, em_size cap, em_u8 out[40])
{
    struct em_fdt h;
    struct em_fdt_token t;
    em_u8 tmp[40] = {0};
    int root = 0, hv = 0, hvOk = 0, child = 0, childOk = 0, match = 0, found = 0;
    const em_u8 *reg = 0, *irq = 0;
    unsigned hvCount = 0, flags = 0;
    if (!out || !em_fdt_open(fdt, cap, &h)) return 0;
    for (;;) {
        if (!em_fdt_next(&h, &t)) return 0;
        if (t.tag == EM_FDT_END) break;
        if (t.tag == EM_FDT_BEGIN && t.depth == 0) {
            if (root || t.name[0]) return 0;
            root = 1;
        } else if (t.depth == 1 && t.tag == EM_FDT_BEGIN) {
            hv = em_streq(t.name, "hypervisor");
            if (hv && ++hvCount != 1) return 0;
            hvOk = 1;
        } else if (t.depth == 1 && hv && t.tag == EM_FDT_PROP && em_streq(t.name, "status")) {
            hvOk = hvOk && em_status_is_okay(t.data,t.len);
        } else if (t.depth == 1 && t.tag == EM_FDT_END_NODE) {
            if (hv && !hvOk) return 0;
            hv = 0;
        } else if (hv && t.depth == 2 && t.tag == EM_FDT_BEGIN) {
            child = childOk = 1; match = 0; reg = irq = 0; flags = 0;
        } else if (hv && child && t.depth == 2 && t.tag == EM_FDT_PROP) {
            unsigned bit = 0;
            if (em_streq(t.name,"compatible")) {bit=1; match=em_list_has(t.data,t.len,"gunyah-resource-manager");}
            else if (em_streq(t.name,"status")) {bit=2; childOk=em_status_is_okay(t.data,t.len);}
            else if (em_streq(t.name,"reg")) {bit=4; if(t.len==16) reg=t.data;}
            else if (em_streq(t.name,"interrupts")) {bit=8; if(t.len==24) irq=t.data;}
            if (bit && flags & bit) return 0;
            flags |= bit;
        } else if (hv && child && t.depth == 2 && t.tag == EM_FDT_END_NODE) {
            child = 0;
            if (!match || !childOk || !hvOk) continue;
            if (found || !reg || !irq) return 0;
            // Our candidate supports two distinct ordinary rising-edge SPIs, not extended ranges.
            if (em_be32(irq) || em_be32(irq+12) || em_be32(irq+4)>987u || em_be32(irq+16)>987u ||
                em_be32(irq+4)==em_be32(irq+16) || em_be32(irq+8)!=1 || em_be32(irq+20)!=1) return 0;
            em_u32 txHi=em_be32(reg), txLo=em_be32(reg+4), rxHi=em_be32(reg+8), rxLo=em_be32(reg+12);
            if (!(txHi|txLo) || !(rxHi|rxLo) || (txHi==rxHi && txLo==rxLo)) return 0;
            for(unsigned i=0;i<16;++i) tmp[i]=reg[i];
            for(unsigned i=0;i<24;++i) tmp[16+i]=irq[i];
            found=1;
        }
    }
    if (!root || !found) return 0;
    for (unsigned i=0;i<40;++i) out[i]=tmp[i];
    return 1;
}
