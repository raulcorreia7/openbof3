#include <bof3/domain/actor/actor_navigation.hpp>
#include <bof3/domain/actor/actor_pool.hpp>
#include <bof3/domain/actor/actor_render.hpp>
#include <bof3/domain/actor/actor_script_selector.hpp>
#include <bof3/domain/actor/script_appearance_ops.hpp>
#include <bof3/domain/actor/script_control_ops.hpp>
#include <bof3/domain/actor/script_motion_ops.hpp>

#include <array>
#include <doctest/doctest.h>

using namespace bof3::domain::actor;

TEST_CASE("domain::actor: owner, spawn slots, turn step, script ops, and screen sprite") {
    std::array<bof3::u8, kActorStride * kActorFieldCount> actors{};
    std::array<bof3::u8, kSpawnedStride * 4> spawned{};
    std::array<bof3::u8, kPartyMemberStride * 3> members{};
    std::array<bof3::u8, kActorStride> scroll{};
    bof3::u8* party_actors = actors.data() + kActorStride * kActorFieldCount;

    CHECK(get_owner(scroll.data(), scroll.data(), members.data(), party_actors) == 2);
    CHECK(get_owner(members.data() + kPartyMemberStride, scroll.data(), members.data(), party_actors) == 1);
    CHECK(get_owner(actors.data(), scroll.data(), members.data(), party_actors) == 0);
    CHECK(get_owner(party_actors, scroll.data(), members.data(), party_actors) == 3);

    start_member_floor_damage(members.data(), 1, 0x33u);
    CHECK(members[kPartyMemberStride + kPartyModeOffset] == 2u);
    CHECK(members[kPartyMemberStride + kPartyStepOffset] == 8u);
    CHECK(members[kPartyMemberStride + kPartyParamVarsOffset] == 0x33u);

    actors[kActorFlagsOffset] = kActorFlagInUse;
    CHECK(find_free_field(actors.data()) == 1);

    const std::array<bof3::u8, 4> actor_script{0x80u, 5u, 0u, 0u};
    actors[kActorAnimDelayOffset] = 1u;
    actors[kActorScriptStepCountOffset] = 4u;
    write_at<bof3::u16>(actors.data(), kActorScriptPcOffset, 0u);
    write_at<const bof3::u8*>(actors.data(), kActorScriptOffset, actor_script.data());
    CHECK(read_actor_state(actors.data()) == 12u);

    CHECK(claim_slot(spawned.data(), 1, 9, -2, 3, 100, 200) == 1);
    CHECK(spawned[kSpawnedStride + kSpawnedTypeOffset] == 6u);
    CHECK(read_at<bof3::i32>(spawned.data() + kSpawnedStride, kSpawnedVxOffset) == -2);

    CHECK(spawn_at(spawned.data(), 2, 4, 1, -1, 10, 20, 30) == 2);
    CHECK(spawned[2 * kSpawnedStride + kSpawnedTypeOffset] == 0x19u);
    CHECK(read_at<bof3::i32>(spawned.data() + 2 * kSpawnedStride, kSpawnedPosZOffset) == 30);

    CHECK(compute_turn_step(1u, 3) == 1);
    CHECK(compute_turn_step(4u, 2) == -1);

    std::array<bof3::u8, 0x10> st{};
    std::array<bof3::u8, 0x10> scratch{};
    std::array<bof3::u8, 0x20> fades{};
    bof3::u16 game_flags = kGameFlagScriptActive;
    bof3::u8 game_req = kGameRequestIdle;
    bof3::u8 scenario_step = 0u;
    bof3::i16 cam_speed = 4;
    bof3::i16 cam_hd = 1;

    const ControlOpsContext ctrl_ctx{
        .self = actors.data(),
        .scratchpad = scratch.data(),
        .game_flags = &game_flags,
    };
    const AppearanceOpsContext app_ctx{
        .self = actors.data(),
        .current_actor = actors.data(),
        .current_member = members.data(),
        .palette_fades = fades.data(),
    };
    const MotionOpsContext mot_ctx{
        .self = actors.data(),
        .scratchpad = scratch.data(),
        .scroll_actor = scroll.data(),
        .game_request = &game_req,
        .scenario_step = &scenario_step,
        .cam_speed = &cam_speed,
        .cam_height_delta = &cam_hd,
    };

    const std::array<bof3::u8, 4> ctrl_wait{kControlOpSetMessageID, 0x01u, 0x23u, 0u};
    CHECK(run_control_opcode(ctrl_ctx, st.data(), ctrl_wait.data(), 7u) == 7u);
    CHECK(read_at<bof3::u16>(st.data(), kScriptMessageIdOffset) == 0x0123u);

    write_at<bof3::u16>(st.data(), kScriptCursorOffset, 0u);
    const std::array<bof3::u8, 2> ctrl_end{kControlOpEndScript, 0u};
    actors[kActorVarsOffset] = 4u;
    run_control_opcode(ctrl_ctx, st.data(), ctrl_end.data(), 0u);
    CHECK((game_flags & kGameFlagScriptActive) == 0u);
    CHECK(actors[kActorModeOffset] == 4u);

    write_at<bof3::u16>(st.data(), kScriptCursorOffset, 0u);
    const std::array<bof3::u8, 6> app_tint{kAppearanceOpAddTint, 10u, 20u, 30u, 0u, 0u};
    run_appearance_opcode(app_ctx, st.data(), app_tint.data(), 0u);
    CHECK(actors[kActorTintROffset] == 10u);
    CHECK(actors[kActorTintGOffset] == 20u);
    CHECK(actors[kActorTintBOffset] == 30u);

    write_at<bof3::u16>(st.data(), kScriptCursorOffset, 0u);
    const std::array<bof3::u8, 4> mot_step{kMotionOpSetScenarioStep, 9u, 0u, 0u};
    run_motion_opcode(mot_ctx, st.data(), mot_step.data(), 0u);
    CHECK(scenario_step == 9u);

    std::array<bof3::u8, kActorStride> spr{};
    spr[kActorVarsOffset + 3u] = 3u;
    write_at<bof3::i16>(spr.data(), kActorScreenXOffset, 100);
    write_at<bof3::i16>(spr.data(), kActorScreenYOffset, 80);
    write_at<bof3::i32>(spr.data(), kActorVelXOffset, 5);
    write_at<bof3::i32>(spr.data(), kActorVelYOffset, 3);
    const std::array<bof3::u8, 8> scripts{0u, 1u, 2u, 4u, 0u, 0u, 0u, 0u};
    static bof3::i32 selected_script = -1;
    start_screen_sprite(
        spr.data(), scripts.data(), [](bof3::i32) -> bof3::i32 { return 0; },
        [](bof3::i32 id) { selected_script = id; });
    CHECK(read_at<bof3::i16>(spr.data(), kActorScreenXOffset) == 105);
    CHECK(read_at<bof3::i16>(spr.data(), kActorScreenYOffset) == 77);
    CHECK(spr[kActorTimerOffset] == 20u);
    CHECK(selected_script == 4);
    fade_screen_sprite(spr.data(), []() {}, []() {}, []() {});
    CHECK(spr[kActorTimerOffset] == 19u);
}
