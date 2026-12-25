#include <bof3/systems/battle/attack_command.hpp>
#include <bof3/systems/battle/command_grid_icon.hpp>
#include <bof3/systems/battle/effect_slots.hpp>
#include <bof3/systems/battle/enemy_initializer.hpp>
#include <bof3/systems/battle/examine_command.hpp>
#include <bof3/systems/battle/levelup_formats.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>

namespace {

using namespace bof3;
using namespace bof3::domain::battle;

struct CmdFake {
    u8 ui_step{};
    u8 ui_mode{};
    u8 phase_step{};
    u8 phase_sub{};
    u8 latch{};
    u8 target{};
    u8 cmd_type{};
    u32 dmg_flags{};
    u8 msg_mode{};
    u8 cmd_count{};
    u16 pressed{};
    u16 confirm_bit{0x0040u};
    u16 cancel_bit{0x0020u};
    i32 panels_dismissed{};
    u32 last_se{};

    static CmdFake* Self(void* u) noexcept { return static_cast<CmdFake*>(u); }

    attack_command::Host Host() noexcept {
        attack_command::Host h{};
        h.user = this;
        h.ui_step = [](void* u) -> u8 { return Self(u)->ui_step; };
        h.set_ui_step = [](void* u, u8 s) { Self(u)->ui_step = s; };
        h.set_phase = [](void* u, u8 st, u8 sb) {
            Self(u)->phase_step = st;
            Self(u)->phase_sub = sb;
        };
        h.set_selection_latch = [](void* u, u8 l) { Self(u)->latch = l; };
        h.reset_repeat = [](void*) {};
        h.target_next = [](void*, u8 s) -> u8 { return s; };
        h.target_prev = [](void*, u8 s) -> u8 { return s; };
        h.wrap_target = [](void*, i32 upper, i32 lower, i32 cand) -> u8 {
            if (cand > upper) {
                return static_cast<u8>(lower);
            }
            if (cand < lower) {
                return static_cast<u8>(upper);
            }
            return static_cast<u8>(cand);
        };
        h.current_target = [](void* u) -> u8 { return Self(u)->target; };
        h.set_target = [](void* u, u8 t) { Self(u)->target = t; };
        h.set_command_type = [](void* u, u8 t) { Self(u)->cmd_type = t; };
        h.set_damage_flag = [](void* u, u32 m) { Self(u)->dmg_flags |= m; };
        h.set_action_name = [](void*, i32, i32) {};
        h.set_message_mode = [](void* u, u8 m) { Self(u)->msg_mode = m; };
        h.dismiss_target_panels = [](void* u) { ++Self(u)->panels_dismissed; };
        h.increment_command_count = [](void* u) { ++Self(u)->cmd_count; };
        h.enemy_count = [](void*) -> u8 { return 3u; };
        h.pressed_buttons = [](void* u) -> u16 { return Self(u)->pressed; };
        h.confirm_mask = [](void* u) -> u16 { return Self(u)->confirm_bit; };
        h.cancel_mask = [](void* u) -> u16 { return Self(u)->cancel_bit; };
        h.repeated_buttons = [](void*, u16 masked) -> u16 { return masked; };
        h.play_se = [](void* u, u32 se) { Self(u)->last_se = se; };
        h.ui_mode = [](void* u) -> u8 { return Self(u)->ui_mode; };
        h.set_ui_mode = [](void* u, u8 m) { Self(u)->ui_mode = m; };
        h.party_count = [](void*) -> u8 { return 3u; };
        return h;
    }
};

TEST_CASE("bof3_domain levelup formats match retail byte strings") {
    CHECK(std::strcmp(levelup_formats::kGainFormat.data(), "%d") == 0);
    CHECK(std::strcmp(levelup_formats::kExpFormat.data(), "%6d") == 0);
    CHECK(std::strcmp(levelup_formats::kLevelFormat.data(), "%2d") == 0);
    CHECK(std::strcmp(levelup_formats::kZennyFormat.data(), "%7d") == 0);
    CHECK(levelup_formats::kDropFormat[0] == '*');
    CHECK(levelup_formats::kDropFormat[5] == '\x1D');
}

TEST_CASE("bof3_domain command grid icon initializes defaults and selects combo script") {
    struct State {
        command_grid_icon::IconState icon{.header_mode = 2u, .arg_count = 1u, .timer = 3u};
        i16 saved_row{};
        u8 selected{};
    } st{};
    command_grid_icon::Host h{
        .user = &st,
        .read_self = [](void* u) -> command_grid_icon::IconState { return static_cast<State*>(u)->icon; },
        .write_self = [](void* u, const command_grid_icon::IconState& s) { static_cast<State*>(u)->icon = s; },
        .panel_row_base = [](void*) -> i16 { return 4; },
        .set_panel_saved_row = [](void* u, i16 r) { static_cast<State*>(u)->saved_row = r; },
        .combo_entry = [](void*, i32 row, u8 col) -> u8 {
            return static_cast<u8>((row == 5 && col == 3u) ? 9u : 0xFFu);
        },
        .select_script = [](void* u, u8 slot) { static_cast<State*>(u)->selected = slot; },
    };
    command_grid_icon::StartIcon(h);
    CHECK(st.icon.draw_layer == command_grid_icon::kDefaultDrawLayer);
    CHECK(st.icon.sheet_page == command_grid_icon::kDefaultSheetPage);
    CHECK(st.icon.active_flags == command_grid_icon::kDefaultActiveFlags);
    CHECK(st.icon.header_mode == 3u);
    CHECK(st.saved_row == 4);
    CHECK(st.selected == 9u);
}

TEST_CASE("bof3_domain enemy initializer applies special boss flags and sets identified after load") {
    struct InitState {
        enemy_initializer::EnemySlotState written{};
        u8 identified{};
        u8 count{};
        bool loaded{};
    } st{};
    enemy_initializer::Host h{
        .user = &st,
        .arm_self = [](void*, u8) {},
        .encounter_info = [](void*, u16) -> enemy_initializer::EncounterInfo {
            return {.scene_id = enemy_initializer::kSpecialSceneIdA, .enemy_type = 42u};
        },
        .scroll_dir = [](void*) -> u8 { return 1u; },
        .sample_height = [](void*, i32, i32) -> i16 { return 12; },
        .select_scene_record = [](void*, u16) {},
        .load_enemy_battler = [](void* u, u8, u16) { static_cast<InitState*>(u)->loaded = true; },
        .set_panel_offset = [](void*, u8, u16) {},
        .is_enemy_defeated = [](void*, u8 type) -> u8 { return type == 42u ? 1u : 0u; },
        .write_slot = [](void* u, u8,
                         const enemy_initializer::EnemySlotState& s) { static_cast<InitState*>(u)->written = s; },
        .set_identified =
            [](void* u, u8, u8 id) {
                auto* p = static_cast<InitState*>(u);
                REQUIRE(p->loaded);
                p->identified = id;
            },
        .increment_enemy_count = [](void* u) { ++static_cast<InitState*>(u)->count; },
    };
    enemy_initializer::InitEnemy(h, 2u, 5u, 100, 200);
    CHECK(st.written.flags == enemy_initializer::kSpecialBossFlags);
    CHECK(st.written.slot == 5u);
    CHECK(st.written.facing == 3u);
    CHECK(st.written.pos_z_int == 12);
    CHECK(st.identified == 1u);
    CHECK(st.count == 1u);
}

TEST_CASE("bof3_domain examine and attack commands handle targeting, confirm, and cancel") {
    CmdFake ex{};
    auto eh = ex.Host();
    examine_command::StartTarget(eh);
    CHECK(ex.target == 3u);
    CHECK(ex.ui_step == 1u);
    ex.pressed = examine_command::kPadRight;
    examine_command::SelectTarget(eh);
    CHECK(ex.target == 4u);
    examine_command::Confirm(eh);
    CHECK(ex.cmd_type == examine_command::kCommandExamine);
    CHECK((ex.dmg_flags & examine_command::kDamageFlagExamining) != 0u);
    CHECK(ex.cmd_count == 1u);

    CmdFake at{};
    auto ah = at.Host();
    attack_command::ShowName(ah);
    CHECK(at.ui_step == 1u);
    attack_command::StartTarget(ah);
    CHECK(at.ui_mode == 1u);
    at.pressed = attack_command::kPadDown;
    attack_command::SelectEnemyTarget(ah);
    CHECK(at.target == 0u);
    CHECK(at.ui_mode == 2u);
    at.pressed = at.cancel_bit;
    attack_command::SelectPartyTarget(ah);
    CHECK(at.ui_mode == 4u);
    attack_command::Cancel(ah);
    CHECK(at.ui_mode == 0u);
    CHECK(at.panels_dismissed == 1);
}

TEST_CASE("bof3_domain effect slots allocate, dispatch active slots, and clear cleanly") {
    std::array<effect_slots::EffectSlot, effect_slots::kEffectSlotCount> slots{};
    const u32 idx = effect_slots::AllocateSlot(slots, 2u, 7u);
    CHECK(idx == 0u);
    CHECK(slots[0].flags == effect_slots::kSlotInUse);
    CHECK(slots[0].slot_mode == 2u);
    CHECK(slots[0].effect_type == 7u);

    i32 dispatched = 0;
    effect_slots::UpdateSlots(
        slots,
        [](void* u, usize, void*, u8 mode) {
            CHECK(mode == 2u);
            ++(*static_cast<i32*>(u));
        },
        &dispatched);
    CHECK(dispatched == 1);

    effect_slots::ClearAllSlots(slots);
    CHECK(slots[0].flags == 0u);
    CHECK(slots[0].effect_type == 0u);
}

} // namespace
