// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "Shared.h"
#include "Y700Dp.h"
struct Screen {
    struct Engine;
    Engine *engine;
    uint32_t link[sm8750dp::kDpLinkBytes/4]{};
    uint32_t *com=nullptr;
    uint32_t *ref=nullptr,*aux=nullptr,*comAux=nullptr,*pipe=nullptr;
    bool audio=true,fail=false,badIrq=false,rejectQhd=false;
    unsigned starts=0,stops=0;
    const uint32_t *epoch=nullptr;
    unsigned issued=0;
    y700dock::Permit permit{};
    explicit Screen(unsigned lanes);
    ~Screen();
    void bindEpoch(const uint32_t *e,unsigned id) {epoch=e;issued=id;}
    void bindShared(y700dock::Permit p) {permit=p;}
    void setEnableMode(unsigned m);
    unsigned activeMode() const;
    bool catalog(erhaidpext::Catalog &) const;
    void choose(erhaidpext::Timing,bool);
    void reconcile(const sm8750dp::PortState &,bool,bool);
    bool linkUp() const;
    bool healthyIrq();
    sm8750dp::DpLink trainedLink() const;
    const uint8_t *audioEdid(size_t &) const;
};
void checkBudget();
