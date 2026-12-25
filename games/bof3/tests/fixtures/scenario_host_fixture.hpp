#pragma once

#include <bof3/systems/core/runtime.hpp>
#include <bof3/assets/schema/types.hpp>

#include <vector>

namespace bof3::test_fixtures {

// Shared fake host for domain scenario unit tests across Acts 1 through 3.
struct ScenarioHostFixture {
    domain::scenario::Cursor cursor{};
    domain::scenario::ScriptVars vars{};
    u16 flags{};
    u8 request{};
    u8 busy{};
    u8 draw_flags{};
    u8 party_sz{3u};
    u8 lead_id{domain::scenario::kCharRyuYoung};
    u8 emi_idx{1u};
    u8 bgm{};
    u16 msg_flags{};
    u16 msg_req{};
    u8 free_slot{2u};
    u8 xa_done{1u};
    u32 flags_bits{};
    i32 last_area{-1};
    i32 last_battle{-1};
    u32 last_msg{};
    i32 clears{};
    i32 spawns{};
    i32 shops{};
    i32 rocks_called{};
    i32 wraps{};
    i32 hp_lost{};
    i8 voice_target{20};
    u16 items_have{1u};
    u8 cam_slot{};
    u8 actor_slot{};
    std::vector<i32> party_presets;

    static ScenarioHostFixture* Self(void* u) noexcept { return static_cast<ScenarioHostFixture*>(u); }

    [[nodiscard]] domain::scenario::Host AsHost() noexcept {
        return {
            .user = this,
            .cursor = &cursor,
            .vars = &vars,
            .setup_party = [](void* u, i32 p) { Self(u)->party_presets.push_back(p); },
            .run_scenario = [](void*, i32) {},
            .scenario_dispatch = [](void*, i32) {},
            .start_scroll = [](void*, i32) {},
            .advance_scroll = [](void*, i32) {},
            .battle_encounter = [](void*, i32, i32, i32) {},
            .battle_scripted = [](void* u, i32 id) { Self(u)->last_battle = id; },
            .area_change = [](void* u, i32 a, i32, i32, i32) { Self(u)->last_area = a; },
            .clear_script = [](void* u) { Self(u)->clears++; },
            .set_script = [](void*) {},
            .set_flag = [](void* u, u32 b) { Self(u)->flags_bits |= (1u << (b & 31u)); },
            .clear_flag = [](void* u, u32 b) { Self(u)->flags_bits &= ~(1u << (b & 31u)); },
            .test_flag = [](void* u, u32 b) -> u8 { return ((Self(u)->flags_bits >> (b & 31u)) & 1u) != 0u ? 1u : 0u; },
            .set_ui_mode = [](void*, i32) {},
            .start_message = [](void* u, u32 m) { Self(u)->last_msg = m; },
            .play_se = [](void*, u32) {},
            .bgm_play = [](void*, i32, i32, i32) {},
            .bgm_pause = [](void*, i32) {},
            .bgm_resume = [](void*, i32) {},
            .bgm_fade_out = [](void*, i32, i32, i32) {},
            .seq_fade_out = [](void*, i32, i32, i32, i32) {},
            .seq_stop = [](void*, i32, i32) {},
            .seq_play = [](void*, i32, i32, i32, i32) {},
            .xa_start = [](void*, i32, i32) {},
            .xa_idle = [](void* u) -> u8 { return Self(u)->xa_done; },
            .rebuild_party = [](void*) {},
            .find_free_spawned = [](void* u) -> u8 { return Self(u)->free_slot; },
            .spawn_camera_actor = [](void* u, u8, const domain::scenario::SpawnCameraSpec&) { Self(u)->spawns++; },
            .set_area_draw_flags = [](void* u, u8 f) { Self(u)->draw_flags = f; },
            .window_busy = [](void* u) -> u8 { return Self(u)->busy; },
            .game_request = [](void* u) -> u8 { return Self(u)->request; },
            .set_game_request = [](void* u, u8 r) { Self(u)->request = r; },
            .game_flags = [](void* u) -> u16 { return Self(u)->flags; },
            .set_game_flags = [](void* u, u16 f) { Self(u)->flags = f; },
            .set_prev_selection = [](void*, u8) {},
            .set_entry_mode = [](void*, u8) {},
            .set_request_type = [](void*, u8) {},
            .party_size = [](void* u) -> u8 { return Self(u)->party_sz; },
            .lead_char_id = [](void* u) -> u8 { return Self(u)->lead_id; },
            .emi_char_index = [](void* u) -> u8 { return Self(u)->emi_idx; },
            .bgm_id = [](void* u) -> u8 { return Self(u)->bgm; },
            .message_flags = [](void* u) -> u16 { return Self(u)->msg_flags; },
            .message_request = [](void* u) -> u16 { return Self(u)->msg_req; },
        };
    }
};

} // namespace bof3::test_fixtures
