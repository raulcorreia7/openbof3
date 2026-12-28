#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/core/setup_script.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <vector>

namespace bof3::script {

using ::core::Span;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;
inline constexpr usize kSetupTestCount = 17u;
inline constexpr usize kSetupVarOpCount = 4u;
inline constexpr usize kTotalSetupTests = kSetupTestCount + kSetupVarOpCount; // 21 retail tests/var-ops
inline constexpr usize kSetupScriptVarCount = 4u;
inline constexpr usize kSetupOpcodeGroupCount = 16u;

enum class SetupTestId : u8 {
    IsScenarioEqual = 0,
    IsAreaEqual = 1,
    TestSceneFlag = 2,
    IsScriptVar0Equal = 3,
    IsScriptVar1Equal = 4,
    IsScriptVar2Equal = 5,
    IsScriptVar3Equal = 6,
    IsScenarioStateEqual = 7,
    IsCellTypeEqual = 8,
    TestScenarioFlag = 9,
    ReservedSlot10 = 10,
    IsLeaderEqual = 11,
    TestEventFlag = 12,
    HasVitalItem = 13,
    IsScenarioAtMost = 14,
    HasPartyFlag = 15,
    IsGeneFound = 16,
    VarSet = 17,
    VarIsEqual = 18,
    VarInc = 19,
    TestNever = 20,
};

struct SetupRecord {
    u8 opcode = 0u;
    std::vector<u8> payload{};
};

inline constexpr usize kSetupFlagTableSize = 256u;

struct SetupStreamState {
    u8 scenario_id = 0u;
    u8 scenario_state = 0u;
    u16 area_id = 0u;
    u8 cell_type = 0u;
    u8 leader_id = 0u;
    std::array<u8, kSetupScriptVarCount> script_vars{};
    std::array<bool, kSetupFlagTableSize> scene_flags{};
    std::array<bool, kSetupFlagTableSize> scenario_flags{};
    std::array<bool, kSetupFlagTableSize> event_flags{};
    std::array<bool, kSetupFlagTableSize> party_flags{};
    std::array<bool, kSetupFlagTableSize> vital_items{};
    std::array<bool, kSetupFlagTableSize> genes_found{};
};

struct SetupStreamResult {
    usize records_executed = 0u;
    usize branches_evaluated = 0u;
    u8 final_scenario_id = 0u;
    std::vector<SetupRecord> records{};
};

enum class SetupHookDecision : u8 {
    Continue = 0, // Proceed with default VM record emission.
    Handled = 1,  // Hook handled the record; suppress appending to SetupStreamResult::records.
};

struct SetupStreamHooks {
    void* userdata = nullptr;
    // Invoked before emitting a non-control setup record; returning Handled suppresses appending to result.records.
    SetupHookDecision (*on_record)(void* userdata, const SetupRecord& record, SetupStreamState& state) = nullptr;
    // Invoked whenever a branch condition test is evaluated.
    void (*on_branch)(void* userdata, u8 test_code, u8 arg, bool result, const SetupStreamState& state) = nullptr;
    // Invoked whenever SetScenarioIdByte changes state.scenario_id.
    void (*on_scenario_change)(void* userdata, u8 old_scenario_id, u8 new_scenario_id,
                               SetupStreamState& state) = nullptr;
};

// Complete 21-test retail Area Setup Stream VM (17 g_AreaScriptTests + 4 g_ScriptFlowOperandHandlers).
class SetupStreamVM {
public:
    SetupStreamVM() noexcept;

    void SetOpcodeLengths(std::array<u8, kSetupOpcodeGroupCount> lengths) noexcept { m_opcode_lengths = lengths; }
    void SetHooks(SetupStreamHooks hooks) noexcept { m_hooks = hooks; }
    [[nodiscard]] const SetupStreamHooks& Hooks() const noexcept { return m_hooks; }

    [[nodiscard]] static bool EvaluateTest(SetupTestId test_id, u8 arg, SetupStreamState& state) noexcept;
    [[nodiscard]] static bool EvaluateRawTest(u8 test_code, u8 arg, SetupStreamState& state) noexcept;

    [[nodiscard]] SetupStreamResult Execute(Span<const u8> stream, SetupStreamState& state) const;

private:
    usize RunBranch(Span<const u8> stream, usize pc, SetupStreamState& state, SetupStreamResult& out) const;
    usize RunIfBlock(Span<const u8> stream, usize pc, bool negate, SetupStreamState& state,
                     SetupStreamResult& out) const;
    usize RunIfChain(Span<const u8> stream, usize pc, SetupStreamState& state, SetupStreamResult& out) const;
    usize SkipBranch(Span<const u8> stream, usize pc) const noexcept;
    usize SkipIfBody(Span<const u8> stream, usize pc) const noexcept;
    usize SkipChainBody(Span<const u8> stream, usize pc) const noexcept;
    usize SkipRecord(Span<const u8> stream, usize pc) const noexcept;
    usize EmitRecord(Span<const u8> stream, usize pc, SetupStreamState& state, SetupStreamResult& out) const;

    std::array<u8, kSetupOpcodeGroupCount> m_opcode_lengths{};
    SetupStreamHooks m_hooks{};
};

} // namespace bof3::script
