#include <bof3/systems/script/actor_script_vm.hpp>
#include <bof3/systems/script/setup_stream_vm.hpp>

#include <doctest/doctest.h>

namespace {

using namespace bof3::script;

TEST_CASE("SetupStreamVM evaluates all 21 retail tests and runs If/IfNot/IfChain streams") {
    SetupStreamVM vm;
    SetupStreamState st{};
    st.scenario_id = 1u;
    st.area_id = 24u;
    st.scenario_state = 3u;
    st.cell_type = 2u;
    st.leader_id = 0u;
    st.script_vars = {10u, 20u, 30u, 40u};
    st.scene_flags[5u] = true;
    st.scenario_flags[7u] = true;
    st.event_flags[9u] = true;
    st.party_flags[2u] = true;
    st.vital_items[4u] = true;
    st.genes_found[1u] = true;

    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::IsScenarioEqual, 1u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::IsAreaEqual, 24u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::TestSceneFlag, 5u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::IsScriptVar0Equal, 10u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::IsScriptVar1Equal, 20u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::IsScriptVar2Equal, 30u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::IsScriptVar3Equal, 40u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::IsScenarioStateEqual, 3u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::IsCellTypeEqual, 2u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::TestScenarioFlag, 7u, st));
    CHECK_FALSE(SetupStreamVM::EvaluateTest(SetupTestId::ReservedSlot10, 0u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::IsLeaderEqual, 0u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::TestEventFlag, 9u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::HasVitalItem, 4u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::IsScenarioAtMost, 2u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::HasPartyFlag, 2u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::IsGeneFound, 1u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::VarSet, 0x02u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::VarIsEqual, 0x02u, st));
    CHECK(SetupStreamVM::EvaluateTest(SetupTestId::VarInc, 0x00u, st));
    CHECK(st.script_vars[0] == 3u);
    CHECK_FALSE(SetupStreamVM::EvaluateTest(SetupTestId::TestNever, 0u, st));

    // Stream: If (IsAreaEqual 24) { record 0x01 } Else { record 0x02 } End, SetScenarioIdByte 2, StreamEnd.
    const std::vector<u8> stream{
        0xF0u, 0x01u, 24u, 0x01u, 0xAAu, 0xBBu, 0xCCu, 0xFDu, 0x02u, 0x11u, 0x22u, 0x33u, 0xFEu, 0xF9u, 0x02u, 0xFFu,
    };
    const auto res = vm.Execute(stream, st);
    CHECK(res.records_executed == 1u);
    REQUIRE(res.records.size() == 1u);
    CHECK(res.records[0].opcode == 0x01u);
    CHECK(res.final_scenario_id == 2u);
}

TEST_CASE("ActorScriptVM executes flow, walk, stage, sound, appearance, wait, control, and motion ops") {
    bof3::overlays::PsxPrimEmitter emitter;
    ActorScriptHost host{};
    host.prim_emitter = &emitter;
    ActorScriptState st{};
    st.actor_id = 7u;

    const std::vector<u8> code{
        0x80u,                     // SetScriptActive
        0x0Du, 5u,    0u,  8u, 0u, // SetPosition (5, 8)
        0xB0u, 0x0Bu,              // PlaySE 11
        0xC0u, 15u,   0u,  0u, 4u, // StartPaletteFade
        0xDCu,                     // SetCellPalette at (5, 8)
        0x84u, 10u,   12u,         // SetTargetPos
        0x85u,                     // CameraScroll
        0x28u,                     // Walk East 1 step (yields)
        0xCDu,                     // FreePaletteFade
        0x81u,                     // ClearScriptActive
        0xE5u,                     // EndScript
    };

    const auto step1 = ActorScriptVM::Step(code, st, host);
    CHECK(step1.yielded);
    CHECK_FALSE(step1.ended);
    CHECK(st.script_active);
    CHECK(emitter.ActivePaletteFadeCount() == 1u);
    CHECK(emitter.CellGetPalette(5u, 8u).has_value());
    CHECK(host.camera_target.x == doctest::Approx(10.0f));
    CHECK(host.camera_target.z == doctest::Approx(12.0f));

    const auto step2 = ActorScriptVM::Step(code, st, host);
    CHECK(step2.ended);
    CHECK_FALSE(st.script_active);
    CHECK(emitter.ActivePaletteFadeCount() == 0u);
}

} // namespace
