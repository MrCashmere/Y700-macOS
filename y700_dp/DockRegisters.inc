// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included inside sm8750dpbridge. Reuse the original window lifetimes.
bool DpBridge::displayReady()
{
    return fMapped && y700dp::clockAccessible(rd(fGcc,y700dp::kGccDisplayAhb)) &&
           y700dp::displayAvailable(rd(fDispCc,kCcMdssGdsc),rd(fDispCc,kCcAhb),
                                    rd(fDispCc,y700dp::kDisplayMdp));
}
uint32_t DpBridge::dockRead(uint64_t a)
{
    if (!fMapped) return ~0u;
    if (a==sm8750hw::kQscratch+sm8750hw::kQsGeneralCfg) return y700_dp_usb_config();
    if (a==kHwTcsrUsb3ClkRef) return rd(fTcsr,a&4095);
    if (a-kHwGcc<0x100000) return rd(fGcc,uint32_t(a-kHwGcc));
    if (a-kHwQmp<kHwQmpBytes) return rd(fQmp,uint32_t(a-kHwQmp));
    if (a-kDpLink<kDpLinkBytes && clocked()) return rd(fDp,kHwDpLink+uint32_t(a-kDpLink));
    return ~0u;
}
void DpBridge::dockWrite(uint64_t a,uint32_t value)
{
    if (!fMapped) return;
    if (a==kHwTcsrUsb3ClkRef) wr(fTcsr,a&4095,value);
    else if (a-kHwGcc<0x100000) wr(fGcc,uint32_t(a-kHwGcc),value);
    else if (a-kHwQmp<kHwQmpBytes) wr(fQmp,uint32_t(a-kHwQmp),value);
    else if (a-kDpLink<kDpLinkBytes && clocked()) wr(fDp,kHwDpLink+uint32_t(a-kDpLink),value);
}
