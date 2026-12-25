#pragma once

// [bof3:scena.program] Clean-room scenario program interface and host contract (SCENA00..SCENA19).
#include <bof3/assets/schema/types.hpp>
#include <bof3/story/data/program_registry.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>

#include <array>
#include <utility>
#include <vector>

namespace bof3::story {

using ::core::i32;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;
inline constexpr u32 kScenarioIdDaunaMine = 0u;
inline constexpr u32 kScenarioIdCedarWoods = 1u;
inline constexpr usize kScenarioScriptVarCount = 4u;

struct ScenarioState {
    u8 scenario_id = 0u;
    u8 step = 0u;
    u8 sub_step = 0u;
    u16 timer = 0u;
    u32 area_id = 0u;
    u32 party_size = 1u;
    u32 pressed_mask = 0u;
    u32 frame_count = 0u;
    bool script_active = false;
    bool fade_busy = false;
    bool message_busy = false;
    bool battle_busy = false;
    bool xa_idle = true;
    std::array<u8, kScenarioScriptVarCount> script_vars{};
};

struct ScenarioAction {
    enum class Kind : u8 {
        None = 0,
        WarpArea,
        StartBattle,
        RequestMessage,
        FadeOut,
        FadeIn,
        PlayBgm,
        PlaySe,
        StartXa,
        SetFlag,
        SetupParty,
        SetCellPalette,
        ShakeCamera,
        AdvanceScenario,
    };

    Kind kind = Kind::None;
    u32 area_id = 0u;
    u32 param_a = 0u;
    u32 param_b = 0u;
    u32 param_c = 0u;
};

struct ScenarioHost {
    ScenarioState state{};
    PsxPrimEmitter* prim_emitter = nullptr;
    std::vector<ScenarioAction> actions{};
    std::vector<std::pair<u32, bool>> flags{};

    void Emit(ScenarioAction action) { actions.push_back(action); }

    void SetFlag(u32 flag_id, bool value = true) {
        bool updated = false;
        for (auto& [k, v] : flags) {
            if (k == flag_id) {
                v = value;
                updated = true;
                break;
            }
        }
        if (!updated) flags.emplace_back(flag_id, value);
        Emit(ScenarioAction{.kind = ScenarioAction::Kind::SetFlag, .param_a = flag_id, .param_b = value ? 1u : 0u});
    }

    [[nodiscard]] bool TestFlag(u32 flag_id) const noexcept {
        for (const auto& [k, v] : flags) {
            if (k == flag_id) return v;
        }
        return false;
    }
};

struct ScenarioProgram {
    u32 scenario_id = 0u;
    StrView name{};
    void (*on_init)(ScenarioHost& host) = nullptr;
    void (*on_frame)(ScenarioHost& host) = nullptr;
    i32 (*probe_position)(ScenarioHost& host, u16 x, u16 y) = nullptr;
    void (*dispatch_state)(ScenarioHost& host, u8 step) = nullptr;
};

// Registers Act 1 SCENA00 (Dauna Mine prologue) and SCENA01 (Cedar Woods through McNeil escape).
void RegisterAct1ScenarioPrograms(ProgramRegistry<ScenarioProgram>& registry);

[[nodiscard]] ScenarioProgram MakeScena00Program() noexcept;
[[nodiscard]] ScenarioProgram MakeScena01Program() noexcept;

} // namespace bof3::story
