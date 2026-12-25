#pragma once

// [bof3:yrall_woods.house] Source: SCENA01 (emi/scenario/scena01/00 :: Scene_BeginCabinRest, Scene_ShowHouseWarning)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::cedar_woods_house {

struct ShopOps {
    void (*open_shop)(void* user){};
};

void HandleShopPrompt(Host& h, const ShopOps& ops) noexcept;

void StepCedarWoodsCutscene(Host& h) noexcept;

void StepCedarWoodsHouse(Host& h, const ShopOps& ops) noexcept;

} // namespace bof3::story::cedar_woods_house
