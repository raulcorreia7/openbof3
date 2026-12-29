#pragma once

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/core/setup_script.hpp>
#include <engine/core/math/vector.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <vector>

namespace bof3::script {

using ::core::f32;
using ::core::Span;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;
using ::core::Vec2;
inline constexpr usize kSetupTestCount = 17u;
inline constexpr usize kSetupVarOpCount = 4u;
inline constexpr usize kTotalSetupTests = kSetupTestCount + kSetupVarOpCount; // 21 retail tests/var-ops
inline constexpr usize kSetupScriptVarCount = 4u;
inline constexpr usize kSetupOpcodeGroupCount = 16u;
inline constexpr usize kRetailDragonGeneCount = 18u;
inline constexpr u32 kRetailDragonGeneMask = (1u << kRetailDragonGeneCount) - 1u;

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

// Retail AreaSetupType record families (high nibble 0x0..0xE of Area_RunSetupRecord).
enum class SetupRecordKind : u8 {
    Entity = 0x0u,
    EntityNoRoute = 0x1u,
    EntityAttached = 0x2u,
    EntityVoiced = 0x3u,
    EntityWithAction = 0x4u,
    EntityAttachedFixedFlags = 0x5u,
    EntityNoSceneRecord = 0x6u,
    EntityBattleEntry = 0x7u,
    EntityBlocker = 0x8u,
    EntitySearchSpot = 0x9u,
    EntityDefRow = 0xAu,
    PartyDefRow = 0xBu,
    ScrollRoute = 0xCu,
    EntityCallback = 0xDu,
    StagedActor = 0xEu,
    Unknown = 0xFFu,
};

struct SetupRecord {
    u8 opcode = 0u;
    std::vector<u8> payload{};
};

struct DecodedSetupRecord {
    SetupRecordKind kind = SetupRecordKind::Unknown;
    u8 raw_opcode = 0u;
    u8 direction = 0u;
    u16 scene_record_id = 0u;
    Vec2 position{0.0f, 0.0f};
    u16 message_id = 0xFFFFu;
    u8 callback_index = 0xFFu;
    u8 route_id = 0u;
    u8 search_flag_bit = 0xFFu;
    u8 reward_item_id = 0u;
    u8 reward_category = 0xFFu;
    u8 search_param = 0u;
    u8 actor_type = 0u;
    u8 link_slot = 0u;
    bool sets_message_id = false;
    bool sets_callback = false;
    bool blocks_walk = false;
    bool semi_transparent = false;
    bool has_position = false;
    bool valid = false;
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

// Unified 18-bit retail found_genes synchronization helpers (SetupTestId::IsGeneFound == 16).
void SyncFoundGenesMaskToSetupState(u32 found_genes_mask, SetupStreamState& state) noexcept;
[[nodiscard]] u32 ExtractFoundGenesMaskFromSetupState(const SetupStreamState& state) noexcept;
[[nodiscard]] constexpr bool TestFoundGeneBit(u32 found_genes_mask, u32 gene_index) noexcept {
    return gene_index < kRetailDragonGeneCount && ((found_genes_mask & (1u << gene_index)) != 0u);
}
[[nodiscard]] constexpr u32 SetFoundGeneBit(u32 found_genes_mask, u32 gene_index) noexcept {
    return gene_index < kRetailDragonGeneCount ? ((found_genes_mask | (1u << gene_index)) & kRetailDragonGeneMask)
                                               : (found_genes_mask & kRetailDragonGeneMask);
}

struct SetupStreamResult {
    usize records_executed = 0u;
    usize branches_evaluated = 0u;
    u8 final_scenario_id = 0u;
    std::vector<SetupRecord> records{};
    std::vector<DecodedSetupRecord> decoded{};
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
    [[nodiscard]] static DecodedSetupRecord DecodeRecord(const SetupRecord& record) noexcept;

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
