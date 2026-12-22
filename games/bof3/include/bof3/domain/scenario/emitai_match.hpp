#pragma once

#include <bof3/domain/scenario/runtime.hpp>

namespace bof3::domain::scenario::emitai_match {

inline constexpr u32 kMsgEmitaiAlt = 34u;
inline constexpr u32 kMsgEmitaiMain = 32u;

struct EmitaiOps {
    void (*init_voice16)(void* user){};
    void (*sweep_voice16)(void* user){};
    i8 (*voice16_target)(void* user){};
};

inline void ChangeEmitaiFacing(Host& h, i32 x_tile, i32 y_tile, i32 base_flags, i32 facing1, i32 facing2,
                               bool clear_prev, u8 prev_val = 0u) noexcept {
    const u8 idx = static_cast<u8>(h.emi_char_index(h.user) & kEmiIndexMask);
    if (idx != 1u && idx != 2u) {
        return;
    }
    h.area_change(h.user, static_cast<i32>(kAreaContestEmitaiFight), TileCoord(x_tile), TileCoord(y_tile),
                  base_flags | (idx == 1u ? facing1 : facing2));
    if (clear_prev) {
        h.set_prev_selection(h.user, prev_val);
    }
}

inline void StepEmitaiIntro(Host& h, const EmitaiOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 0u:
        if ((h.message_flags(h.user) & kFrontendConfirm) == 0u) {
            break;
        }
        if (h.vars->bytes[0] == 1u) {
            h.vars->bytes[0] = 0u;
            WaitMessage(h, kMsgEmitaiAlt, 1u);
        } else {
            h.vars->bytes[0] = 0u;
            WaitMessage(h, kMsgEmitaiMain, 2u);
        }
        break;
    case 1u:
        if (h.game_request(h.user) != kRequestMessage) {
            WaitMessage(h, kMsgEmitaiMain, 2u);
        }
        break;
    case 2u:
        if (h.game_request(h.user) != kRequestMessage) {
            h.cursor->sub_step = h.vars->bytes[0] == 3u ? 6u : 5u;
        }
        break;
    case 5u:
        h.clear_script(h.user);
        h.vars->bytes[0] = 0u;
        ReturnToStart(h);
        break;
    case 6u:
        h.vars->bytes[0] = 5u;
        h.cursor->sub_step = 7u;
        break;
    case 7u:
        if (h.vars->bytes[0] == 6u) {
            h.vars->bytes[0] = 0u;
            h.cursor->sub_step = 8u;
            h.set_flag(h.user, 0x28u);
            ChangeEmitaiFacing(h, 53, 7, kAreaEntryLoad, kFacingUp, 0, false);
        }
        break;
    case 8u:
        h.seq_stop(h.user, 0, 0);
        h.play_se(h.user, AreaSe(8u));
        ops.init_voice16(h.user);
        h.cursor->sub_step = 9u;
        break;
    default:
        break;
    }
}

inline void StepEmitaiSweep(Host& h, const EmitaiOps& ops) noexcept {
    switch (h.cursor->sub_step) {
    case 9u:
        if (h.vars->bytes[0] == 1u) {
            h.cursor->sub_step = 10u;
        }
        break;
    case 10u:
        if (h.vars->bytes[0] == 5u) {
            h.cursor->sub_step = 11u;
            h.cursor->timer = 0u;
        }
        break;
    case 11u:
        if (++h.cursor->timer >= 200u) {
            h.play_se(h.user, AreaSe(9u));
            h.cursor->timer = 0u;
            h.cursor->sub_step = 12u;
        }
        ops.sweep_voice16(h.user);
        if (ops.voice16_target(h.user) < 9) {
            h.play_se(h.user, AreaSe(9u));
            h.cursor->timer = 0u;
            h.cursor->sub_step = 12u;
        }
        break;
    case 12u:
        if (h.vars->bytes[0] == 6u) {
            h.bgm_play(h.user, 0x4E, static_cast<i32>(kBgmCueLevel), static_cast<i32>(kBgmCueShape));
            h.cursor->sub_step = 15u;
        }
        break;
    case 15u:
        if (h.vars->bytes[0] == 0x0Fu) {
            h.cursor->sub_step = 16u;
            h.set_flag(h.user, 0x29u);
            ChangeEmitaiFacing(h, 53, 7, kAreaEntryLoad, kFacingRight, kFacingUpRight, true, kSlotNone);
        }
        break;
    case 16u:
        h.play_se(h.user, AreaSe(8u));
        h.cursor->sub_step = 21u;
        break;
    default:
        break;
    }
}

inline void StepEmitaiFinish(Host& h) noexcept {
    switch (h.cursor->sub_step) {
    case 26u:
        if (h.vars->bytes[0] == 0x0Eu) {
            h.cursor->sub_step = 27u;
            ChangeEmitaiFacing(h, 52, 9, kAreaEntryLoad | kAreaEntryAlt, kFacingUpRight, kFacingUp, true, 0x4Eu);
        }
        break;
    case 27u:
        if (h.vars->bytes[0] == 0x15u) {
            h.cursor->sub_step = 28u;
            h.area_change(h.user, static_cast<i32>(kAreaContestOuter), TileCoord(40), TileCoord(173), 0x88);
            h.set_prev_selection(h.user, 0x4Fu);
        }
        break;
    case 28u:
        if (h.vars->bytes[0] == 1u) {
            h.start_scroll(h.user, 0);
            h.cursor->sub_step = 29u;
            h.set_flag(h.user, 0x2Cu);
        }
        break;
    case 29u:
        if (h.vars->bytes[0] == 0x0Au) {
            h.cursor->sub_step = 30u;
            h.set_flag(h.user, 0x2Bu);
            ChangeEmitaiFacing(h, 52, 7, kAreaEntryLoad | kAreaEntryAlt, kFacingDownRight, kFacingRight, false);
        }
        break;
    case 30u:
        if (h.vars->bytes[0] == 1u) {
            h.clear_script(h.user);
            ReturnToStart(h);
        }
        break;
    default:
        break;
    }
}

inline void StepEmitaiMatchEnd(Host& h) noexcept {
    if (h.cursor->sub_step >= 26u) {
        StepEmitaiFinish(h);
        return;
    }
    switch (h.cursor->sub_step) {
    case 21u:
        if (h.vars->bytes[0] == 0x11u) {
            h.cursor->sub_step = 22u;
            h.set_flag(h.user, 0x2Au);
            h.area_change(h.user, static_cast<i32>(kAreaContestEmitaiFight), TileCoord(90), TileCoord(6),
                          kAreaEntryLoad | kFacingDownRight);
            h.set_prev_selection(h.user, kSlotNone);
        }
        break;
    case 22u:
        if (h.vars->bytes[0] == 0x10u) {
            h.cursor->sub_step = 24u;
            h.vars->bytes[2] = 2u;
            ChangeEmitaiFacing(h, 197, 14, kAreaEntryLoad, kFacingDownLeft, kFacingDown, true, kSlotNone);
        }
        break;
    case 24u:
        if (h.vars->bytes[0] == 6u) {
            h.play_se(h.user, AreaSe(9u));
            h.battle_scripted(h.user, static_cast<i32>(kBattleContestEmitai));
            h.cursor->sub_step = 25u;
        }
        break;
    case 25u:
        if (h.vars->bytes[0] == 0x0Au) {
            h.set_flag(h.user, 0x3Cu);
            h.cursor->sub_step = 26u;
            const u8 idx = static_cast<u8>(h.emi_char_index(h.user) & kEmiIndexMask);
            if (idx == 1u || idx == 2u) {
                h.setup_party(h.user, idx == 1u ? 8 : 7);
            }
        }
        break;
    default:
        break;
    }
}

inline void StepEmitaiFight(Host& h, const EmitaiOps& ops) noexcept {
    if (h.cursor->sub_step <= 8u) {
        StepEmitaiIntro(h, ops);
    } else if (h.cursor->sub_step <= 16u) {
        StepEmitaiSweep(h, ops);
    } else {
        StepEmitaiMatchEnd(h);
    }
}

} // namespace bof3::domain::scenario::emitai_match
