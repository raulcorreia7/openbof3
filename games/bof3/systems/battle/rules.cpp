#include <bof3/systems/battle/attack_command.hpp>
#include <bof3/systems/battle/command_grid_icon.hpp>
#include <bof3/systems/battle/effect_slots.hpp>
#include <bof3/systems/battle/encounter_pacing.hpp>
#include <bof3/systems/battle/enemy_initializer.hpp>
#include <bof3/systems/battle/examine_command.hpp>

#include <algorithm>
#include <limits>

namespace bof3 {

// --- EncounterPacing ---

bool EncounterPacing::DefaultContains(Zone zone, u32 x, u32 y) noexcept {
    return zone.left <= x && x <= zone.right && zone.top <= y && y <= zone.bottom;
}

EncounterPacing::Threshold EncounterPacing::DefaultArm(u32 base, u32 cap, u32 previous, bool keep,
                                                       Providers providers) {
    if (!base) return {};
    if (keep && previous) return {std::min(base, previous)};
    u32 steps = base + std::min(cap, providers.random(providers.ctx));
    const u32 count = providers.party_size(providers.ctx);
    const auto worn = [&](bool mantle) {
        for (u32 i = 0; i < count; ++i) {
            if (providers.equipped(providers.ctx, i, mantle)) return true;
        }
        return false;
    };
    if (worn(true)) steps *= 2;
    return {steps, worn(false)};
}

u32 EncounterPacing::DefaultDistance(u32 steps, bool running) noexcept {
    return running ? steps : static_cast<u32>(u64{steps} * kWalkDistanceNumerator / kWalkDistanceDenominator);
}

EncounterPacing::Route EncounterPacing::DefaultRoute(Approach a, i32 last_draw) noexcept {
    if (a.distance < a.threshold || a.blocked || a.hidden || (!a.on_map && a.draw_time > last_draw)) return Route::Wait;
    return a.on_map ? Route::World : Route::Field;
}

u32 EncounterPacing::ScaledDistance(u32 value) const noexcept {
    if (percent == kDefaultPercent) return value;
    if (percent == 0u) return 0u;
    const auto scaled = static_cast<u64>(value) * percent / kDefaultPercent;
    return static_cast<u32>(std::min<u64>(scaled, std::numeric_limits<u32>::max()));
}

u32 EncounterPacing::FinalDistance(u32 steps, bool running) const noexcept {
    const u32 scaled = ScaledDistance(distance(steps, running));
    if (percent == 0u) return 0u;
    return distance_modifier.Modulate(scaled, running);
}

namespace core::battle {

namespace examine_command {

constexpr i32 kEnemyTargetMin = 3;
constexpr u32 kEnemyTargetStart = 3u;
constexpr u8 kExamineUiStepCancel = 3u;

void StepEnemyTarget(Host& h, u16 trigger) noexcept {
    const i32 upper = static_cast<i32>(h.enemy_count(h.user)) + 2;
    if ((trigger & kPadRight) != 0u) {
        const i32 next = static_cast<i32>(static_cast<i8>(h.current_target(h.user))) + 1;
        h.set_target(h.user, h.target_next(h.user, h.wrap_target(h.user, upper, kEnemyTargetMin, next)));
        h.play_se(h.user, kSoundCursorMove);
    }
    if ((trigger & kPadLeft) != 0u) {
        const i32 prev = static_cast<i32>(static_cast<i8>(h.current_target(h.user))) - 1;
        h.set_target(h.user, h.target_prev(h.user, h.wrap_target(h.user, upper, kEnemyTargetMin, prev)));
        h.play_se(h.user, kSoundCursorMove);
    }
}

void StartTarget(Host& h) noexcept {
    h.set_target(h.user, h.target_next(h.user, kEnemyTargetStart));
    h.set_action_name(h.user, 2, 0);
    h.set_selection_latch(h.user, 1u);
    h.reset_repeat(h.user);
    h.set_ui_step(h.user, static_cast<u8>(h.ui_step(h.user) + 1u));
}

void SelectTarget(Host& h) noexcept {
    const u16 held = h.pressed_buttons(h.user);
    if ((held & h.cancel_mask(h.user)) != 0u) {
        h.set_ui_step(h.user, kExamineUiStepCancel);
        return;
    }
    if ((held & h.confirm_mask(h.user)) != 0u) {
        h.set_ui_step(h.user, 2u);
        return;
    }
    StepEnemyTarget(h, h.repeated_buttons(h.user, static_cast<u16>(held & kPadDirectional)));
}

void Confirm(Host& h) noexcept {
    h.play_se(h.user, kSoundConfirm);
    h.set_selection_latch(h.user, 0u);
    h.set_command_type(h.user, kCommandExamine);
    h.set_damage_flag(h.user, kDamageFlagExamining);
    h.set_message_mode(h.user, 2u);
    h.set_phase(h.user, 1u, 0u);
    h.set_ui_step(h.user, 0u);
    h.increment_command_count(h.user);
}

void Cancel(Host& h) noexcept {
    h.play_se(h.user, kSoundCancel);
    h.dismiss_target_panels(h.user);
    h.set_selection_latch(h.user, 0u);
    h.set_phase(h.user, 2u, 0u);
    h.set_ui_step(h.user, 0u);
}

} // namespace examine_command

namespace attack_command {

constexpr u8 kAttackUiModeConfirm = 3u;
constexpr u8 kAttackUiModeCancel = 4u;

void ShowName(Host& h) noexcept {
    h.set_action_name(h.user, 0, 0);
    h.set_ui_step(h.user, static_cast<u8>(h.ui_step(h.user) + 1u));
}

void StartTarget(Host& h) noexcept {
    h.set_target(h.user, h.target_next(h.user, examine_command::kEnemyTargetStart));
    const u8 mode = h.ui_mode(h.user);
    h.set_selection_latch(h.user, 1u);
    h.reset_repeat(h.user);
    h.set_ui_mode(h.user, static_cast<u8>(mode + 1u));
}

void SelectEnemyTarget(Host& h) noexcept {
    const u16 held = h.pressed_buttons(h.user);
    if ((held & h.cancel_mask(h.user)) != 0u) {
        h.set_ui_mode(h.user, kAttackUiModeCancel);
        return;
    }
    if ((held & h.confirm_mask(h.user)) != 0u) {
        h.set_ui_mode(h.user, kAttackUiModeConfirm);
        return;
    }
    const u16 trigger = h.repeated_buttons(h.user, static_cast<u16>(held & examine_command::kPadDirectional));
    if ((trigger & (kPadUp | kPadDown)) != 0u) {
        h.set_target(h.user, h.target_next(h.user, 0u));
        h.set_ui_mode(h.user, static_cast<u8>(h.ui_mode(h.user) + 1u));
        h.play_se(h.user, examine_command::kSoundCursorMove);
        return;
    }
    examine_command::StepEnemyTarget(h, trigger);
}

void SelectPartyTarget(Host& h) noexcept {
    const u16 held = h.pressed_buttons(h.user);
    if ((held & h.cancel_mask(h.user)) != 0u) {
        h.set_ui_mode(h.user, kAttackUiModeCancel);
        return;
    }
    if ((held & h.confirm_mask(h.user)) != 0u) {
        h.set_ui_mode(h.user, kAttackUiModeConfirm);
        return;
    }
    const u16 trigger = h.repeated_buttons(h.user, static_cast<u16>(held & examine_command::kPadDirectional));
    if ((trigger & (kPadUp | kPadDown)) != 0u) {
        h.set_target(h.user, h.target_next(h.user, examine_command::kEnemyTargetStart));
        h.set_ui_mode(h.user, static_cast<u8>(h.ui_mode(h.user) - 1u));
        h.play_se(h.user, examine_command::kSoundCursorMove);
        return;
    }
    const i32 upper = static_cast<i32>(h.party_count(h.user)) - 1;
    if ((trigger & examine_command::kPadRight) != 0u) {
        const i32 next = static_cast<i32>(static_cast<i8>(h.current_target(h.user))) + 1;
        h.set_target(h.user, h.target_next(h.user, h.wrap_target(h.user, upper, 0, next)));
        h.play_se(h.user, examine_command::kSoundCursorMove);
    }
    if ((trigger & examine_command::kPadLeft) != 0u) {
        const i32 prev = static_cast<i32>(static_cast<i8>(h.current_target(h.user))) - 1;
        h.set_target(h.user, h.target_prev(h.user, h.wrap_target(h.user, upper, 0, prev)));
        h.play_se(h.user, examine_command::kSoundCursorMove);
    }
}

void Confirm(Host& h) noexcept {
    h.play_se(h.user, examine_command::kSoundConfirm);
    h.set_selection_latch(h.user, 0u);
    h.set_command_type(h.user, kCommandAttack);
    h.set_message_mode(h.user, 2u);
    h.set_phase(h.user, 1u, 0u);
    h.set_ui_step(h.user, 0u);
    h.set_ui_mode(h.user, 0u);
    h.increment_command_count(h.user);
}

void Cancel(Host& h) noexcept {
    examine_command::Cancel(h);
    h.set_ui_mode(h.user, 0u);
}

} // namespace attack_command

namespace enemy_initializer {

void InitEnemy(Host& h, u8 enemy_slot, u16 enemy_index, i32 x, i32 y) noexcept {
    h.arm_self(h.user, enemy_slot);
    const EncounterInfo info = h.encounter_info(h.user, enemy_index);
    const bool special = info.scene_id == kSpecialSceneIdA || info.scene_id == kSpecialSceneIdB;

    EnemySlotState s{};
    s.flags = special ? kSpecialBossFlags : kActorFlagInUse;
    s.draw_layer = kDefaultEnemyLayer;
    s.slot = static_cast<u8>(enemy_slot + kEnemySlotBase);
    s.facing = static_cast<u8>(h.scroll_dir(h.user) ^ 2u);
    s.script_record = kScriptRecordUnset;
    s.pos_x = x;
    s.pos_y = y;
    s.pos_z_int = h.sample_height(h.user, x, y);
    s.scene_id = info.scene_id;

    h.write_slot(h.user, enemy_slot, s);
    h.select_scene_record(h.user, info.scene_id);
    h.load_enemy_battler(h.user, enemy_slot, enemy_index);
    h.set_panel_offset(h.user, enemy_slot, enemy_index);
    h.set_identified(h.user, enemy_slot, h.is_enemy_defeated(h.user, info.enemy_type));
    h.increment_enemy_count(h.user);
}

} // namespace enemy_initializer

namespace effect_slots {

void ResetSlot(EffectSlot& slot) noexcept {
    slot.flags = 0u;
    slot.effect_type = 0u;
    slot.slot_mode = 0u;
    slot.mode = 0u;
    slot.step = 0u;
    slot.sub_vars = 0u;
    slot.pick_vars = 0u;
    slot.scale_flag = 0u;
    slot.tint_r = 0u;
    slot.tint_g = 0u;
    slot.tint_b = 0u;
}

u32 AllocateSlot(std::span<EffectSlot> slots, u8 slot_mode, u8 effect_type) noexcept {
    for (usize i = 0u; i < slots.size(); ++i) {
        if ((slots[i].flags & kSlotInUse) == 0u) {
            slots[i].flags |= kSlotInUse;
            slots[i].slot_mode = slot_mode;
            slots[i].effect_type = effect_type;
            return static_cast<u32>(i);
        }
    }
    return kSlotNone;
}

void ClearAllSlots(std::span<EffectSlot> slots) noexcept {
    for (EffectSlot& slot : slots) {
        ResetSlot(slot);
    }
}

void UpdateSlots(std::span<const EffectSlot> slots, DispatchFn dispatch, void* user) noexcept {
    for (usize i = 0u; i < slots.size(); ++i) {
        if (slots[i].flags != 0u) {
            dispatch(user, i, slots[i].target, slots[i].slot_mode);
        }
    }
}

} // namespace effect_slots

namespace command_grid_icon {

void StartIcon(Host& h) noexcept {
    IconState s = h.read_self(h.user);
    s.draw_layer = kDefaultDrawLayer;
    s.sheet_page = kDefaultSheetPage;
    s.sheet_row = kDefaultSheetRow;
    s.active_flags = kDefaultActiveFlags;
    s.clut_select = kDefaultClutSelect;
    s.palette_8bit = kDefaultPalette8Bit;
    s.rotation = 0u;
    s.script_section = kDefaultScriptSection;
    s.mirror = 0u;
    s.script_record = kDefaultScriptRecord;
    s.pos_z = 0;

    const i16 row_base = h.panel_row_base(h.user);
    const u8 slot = h.combo_entry(h.user, static_cast<i32>(row_base) + static_cast<i32>(s.arg_count), s.timer);
    if (slot != kSlotNone) {
        h.select_script(h.user, slot);
    }
    h.set_panel_saved_row(h.user, row_base);
    s.header_mode = static_cast<u8>(s.header_mode + 1u);
    h.write_self(h.user, s);
}

} // namespace command_grid_icon

} // namespace core::battle

} // namespace bof3
