#pragma once

// [bof3:yrall_woods.house] Source: SCENA01 (emi/scenario/scena01/00 :: Scene_BeginCabinRest, Scene_ShowHouseWarning)
#include <bof3/systems/core/runtime.hpp>

namespace bof3::story::cedar_woods_house {

struct ShopOps {
    void (*open_shop)(void* user){};
};

inline void HandleShopPrompt(Host& h, const ShopOps& ops) noexcept {
    if (h.game_request(h.user) == kRequestMessage) {
        return;
    }
    if (h.vars->bytes[0] == 0xC8u) {
        ops.open_shop(h.user);
        h.cursor->sub_step = 3u;
    } else if (h.vars->bytes[0] == 0xC9u) {
        FinishScriptAndReset(h, true);
    }
}

inline void StepCedarWoodsCutscene(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        if (h.vars->bytes[0] == 0x64u) {
            h.vars->bytes[0] = 0u;
            h.set_ui_mode(h.user, kUiLongFadeOut);
            h.cursor->sub_step = 0x14u;
        }
        if (h.vars->bytes[0] == 0x65u) {
            FinishScriptAndReset(h, true);
        }
        break;
    case 0x14u:
        if (h.window_busy(h.user) == 0u) {
            h.set_area_draw_flags(h.user, 0u);
            h.rebuild_party(h.user);
            h.cursor->sub_step = 0x15u;
            h.seq_fade_out(h.user, 0, 0, 4, 0x1E);
        }
        break;
    case 0x15u:
        h.xa_start(h.user, 0, 1);
        h.cursor->sub_step = 0x16u;
        break;
    case 0x16u:
        if (h.xa_idle(h.user) != 0u) {
            h.cursor->sub_step = 0x17u;
        }
        break;
    case 0x17u: {
        h.vars->bytes[2] = 5u;
        h.cursor->sub_step = 0x18u;
        const bool three = h.party_size(h.user) == 3u;
        const i32 x = three ? TileCoord(0x51) : TileCoord(0x50);
        const i32 y = three ? TileCoord(8) : TileCoord(5);
        const i32 entry = kAreaEntryLoad | (three ? kFacingDown : kFacingDownLeft);
        h.area_change(h.user, static_cast<i32>(kAreaCedarWoodsHouse), x, y, entry);
        h.bgm_play(h.user, 7, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
        break;
    }
    default:
        break;
    }
}

inline void StepCedarWoodsHouse(Host& h, const ShopOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 1u:
    case 0x18u:
        if (h.vars->bytes[0] == 1u) {
            FinishScriptAndReset(h, false);
        }
        break;
    case 2u:
    case 7u:
        HandleShopPrompt(h, ops);
        break;
    case 3u:
    case 8u:
        if (h.game_request(h.user) == kRequestIdle) {
            FinishScriptAndReset(h, true);
        }
        break;
    default:
        StepCedarWoodsCutscene(h);
        break;
    }
}

} // namespace bof3::story::cedar_woods_house
