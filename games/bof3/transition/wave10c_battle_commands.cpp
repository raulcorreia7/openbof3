#include <bof3/domain/battle/attack_command.hpp>
#include <bof3/domain/battle/examine_command.hpp>
#include <bof3/domain/state/record_io.hpp>

namespace {

using Callback = void (*)();
using bof3::domain::state::read_at;
using bof3::domain::state::write_at;

inline constexpr bof3::usize kPanelTaskStride = 0x28u;
inline constexpr bof3::usize kPanelStateOffset = 0x03u;
inline constexpr bof3::usize kBattlePhaseStepOffset = 0x01u;
inline constexpr bof3::usize kBattlePhaseSubOffset = 0x02u;
inline constexpr bof3::usize kBattleUiStepOffset = 0x03u;
inline constexpr bof3::usize kBattleUiModeOffset = 0x04u;
inline constexpr bof3::usize kBattleLatchOffset = 0x0Fu;
inline constexpr bof3::usize kBattlePartyCountOffset = 0x10u;
inline constexpr bof3::usize kBattleEnemyCountOffset = 0x12u;
inline constexpr bof3::usize kBattleCmdCountOffset = 0x23u;
inline constexpr bof3::usize kTurnTargetOffset = 0x00u;
inline constexpr bof3::usize kTurnTypeOffset = 0x01u;
inline constexpr bof3::usize kTurnDmgFlagsOffset = 0x0Cu;

extern "C" {
void Battle_SetTextActionName(bof3::i32 cat, bof3::i32 id);
void Battle_ShowMessage(bof3::u8* slot);
bof3::u8 Battle_TargetNext(bof3::u8 start);
bof3::u8 Battle_TargetPrev(bof3::u8 start);
bof3::u8 Battle_WrapTargetIndex(bof3::i32 upper, bof3::i32 lower, bof3::i32 candidate);
bof3::u16 INPUT_GetRepeatedButtons(bof3::u16 masked);
void session_repeat_reset(bof3::i32 zero);
void SND_SEPlay(bof3::u32 se_id);

extern bof3::u8 g_UIPanelTasks[];
extern bof3::u8 g_Battle[];
extern bof3::u8* g_BattleActorTurn__emi_battle_battle_03;
extern bof3::u8* g_BattleMessageSlot;
extern bof3::u16 g_InputMasks[];
extern bof3::u8 g_PadStates[];
} // extern "C"

void populate_examine_host(bof3::domain::battle::examine_command::Host& h) noexcept {
    h.ui_step = [](void*) -> bof3::u8 { return read_at<bof3::u8>(g_Battle, kBattleUiStepOffset); };
    h.set_ui_step = [](void*, bof3::u8 s) { write_at<bof3::u8>(g_Battle, kBattleUiStepOffset, s); };
    h.set_phase = [](void*, bof3::u8 step, bof3::u8 sub) {
        write_at<bof3::u8>(g_Battle, kBattlePhaseStepOffset, step);
        write_at<bof3::u8>(g_Battle, kBattlePhaseSubOffset, sub);
    };
    h.set_selection_latch = [](void*, bof3::u8 l) { write_at<bof3::u8>(g_Battle, kBattleLatchOffset, l); };
    h.reset_repeat = [](void*) { session_repeat_reset(0); };
    h.target_next = [](void*, bof3::u8 s) -> bof3::u8 { return Battle_TargetNext(s); };
    h.target_prev = [](void*, bof3::u8 s) -> bof3::u8 { return Battle_TargetPrev(s); };
    h.wrap_target = [](void*, bof3::i32 u, bof3::i32 l, bof3::i32 c) -> bof3::u8 {
        return Battle_WrapTargetIndex(u, l, c);
    };
    h.current_target = [](void*) -> bof3::u8 {
        return read_at<bof3::u8>(g_BattleActorTurn__emi_battle_battle_03, kTurnTargetOffset);
    };
    h.set_target = [](void*, bof3::u8 t) {
        write_at<bof3::u8>(g_BattleActorTurn__emi_battle_battle_03, kTurnTargetOffset, t);
    };
    h.set_command_type = [](void*, bof3::u8 t) {
        write_at<bof3::u8>(g_BattleActorTurn__emi_battle_battle_03, kTurnTypeOffset, t);
    };
    h.set_damage_flag = [](void*, bof3::u32 m) {
        const bof3::u32 cur = read_at<bof3::u32>(g_BattleActorTurn__emi_battle_battle_03, kTurnDmgFlagsOffset);
        write_at<bof3::u32>(g_BattleActorTurn__emi_battle_battle_03, kTurnDmgFlagsOffset, cur | m);
    };
    h.set_action_name = [](void*, bof3::i32 c, bof3::i32 id) { Battle_SetTextActionName(c, id); };
    h.set_message_mode = [](void*, bof3::u8 m) { write_at<bof3::u8>(g_BattleMessageSlot, 0x01u, m); };
    h.dismiss_target_panels = [](void*) {
        write_at<bof3::u8>(g_UIPanelTasks, (3u * kPanelTaskStride) + kPanelStateOffset, 1u);
        write_at<bof3::u8>(g_UIPanelTasks, (2u * kPanelTaskStride) + kPanelStateOffset, 1u);
        Battle_ShowMessage(g_BattleMessageSlot);
    };
    h.increment_command_count = [](void*) {
        const bof3::u8 c = read_at<bof3::u8>(g_Battle, kBattleCmdCountOffset);
        write_at<bof3::u8>(g_Battle, kBattleCmdCountOffset, static_cast<bof3::u8>(c + 1u));
    };
    h.enemy_count = [](void*) -> bof3::u8 { return read_at<bof3::u8>(g_Battle, kBattleEnemyCountOffset); };
    h.pressed_buttons = [](void*) -> bof3::u16 { return read_at<bof3::u16>(g_PadStates, 4u); };
    h.confirm_mask = [](void*) -> bof3::u16 { return g_InputMasks[7]; };
    h.cancel_mask = [](void*) -> bof3::u16 { return g_InputMasks[8]; };
    h.repeated_buttons = [](void*, bof3::u16 masked) -> bof3::u16 { return INPUT_GetRepeatedButtons(masked); };
    h.play_se = [](void*, bof3::u32 se) { SND_SEPlay(se); };
}

bof3::domain::battle::attack_command::Host make_attack_host() noexcept {
    bof3::domain::battle::attack_command::Host h{};
    populate_examine_host(h);
    h.ui_mode = [](void*) -> bof3::u8 { return read_at<bof3::u8>(g_Battle, kBattleUiModeOffset); };
    h.set_ui_mode = [](void*, bof3::u8 m) { write_at<bof3::u8>(g_Battle, kBattleUiModeOffset, m); };
    h.party_count = [](void*) -> bof3::u8 { return read_at<bof3::u8>(g_Battle, kBattlePartyCountOffset); };
    return h;
}

void examine_start_fn() {
    bof3::domain::battle::examine_command::Host h{};
    populate_examine_host(h);
    bof3::domain::battle::examine_command::start_target(h);
}
void examine_select_fn() {
    bof3::domain::battle::examine_command::Host h{};
    populate_examine_host(h);
    bof3::domain::battle::examine_command::select_target(h);
}
void examine_confirm_fn() {
    bof3::domain::battle::examine_command::Host h{};
    populate_examine_host(h);
    bof3::domain::battle::examine_command::confirm(h);
}
void examine_cancel_fn() {
    bof3::domain::battle::examine_command::Host h{};
    populate_examine_host(h);
    bof3::domain::battle::examine_command::cancel(h);
}

void attack_show_name_fn() {
    auto h = make_attack_host();
    bof3::domain::battle::attack_command::show_name(h);
}
void attack_update_mode_fn();
void attack_start_fn() {
    auto h = make_attack_host();
    bof3::domain::battle::attack_command::start_target(h);
}
void attack_select_enemy_fn() {
    auto h = make_attack_host();
    bof3::domain::battle::attack_command::select_enemy_target(h);
}
void attack_select_party_fn() {
    auto h = make_attack_host();
    bof3::domain::battle::attack_command::select_party_target(h);
}
void attack_confirm_fn() {
    auto h = make_attack_host();
    bof3::domain::battle::attack_command::confirm(h);
}
void attack_cancel_fn() {
    auto h = make_attack_host();
    bof3::domain::battle::attack_command::cancel(h);
}

} // namespace

extern "C" {

extern const Callback g_BattleExamineStepHandlers[4] = {
    examine_start_fn,
    examine_select_fn,
    examine_confirm_fn,
    examine_cancel_fn,
};
void Battle_UpdateExamineCommand(void) {
    g_BattleExamineStepHandlers[read_at<bof3::u8>(g_Battle, kBattleUiStepOffset)]();
}

extern const Callback g_BattleAttackCommandStepHandlers[7] = {
    attack_show_name_fn,    attack_update_mode_fn, attack_start_fn,  attack_select_enemy_fn,
    attack_select_party_fn, attack_confirm_fn,     attack_cancel_fn,
};
void Battle_UpdateAttackCommand(void) {
    g_BattleAttackCommandStepHandlers[read_at<bof3::u8>(g_Battle, kBattleUiStepOffset)]();
}

} // extern "C"

namespace {
void attack_update_mode_fn() {
    g_BattleAttackCommandStepHandlers[read_at<bof3::u8>(g_Battle, kBattleUiModeOffset) + 2u]();
}
} // namespace
