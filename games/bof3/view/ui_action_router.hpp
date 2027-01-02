#pragma once

// Drains EngineUI::poll_ui_action events from the host and translates document UI actions
// into controller pulses and local menu state.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <array>
#include <deque>
#include <sdk/contract.hpp>
#include <sdk/game_api.hpp>

namespace bof3::view {

using ::core::i32;
using ::core::StrView;
using ::core::u32;
using ::core::u64;
using ::core::u8;

inline constexpr std::array<StrView, 11> kPartyPortraitSrc{{
    "game://ui/portrait_ryu.png",
    "game://ui/portrait_nina.png",
    "game://ui/portrait_garr.png",
    "game://ui/portrait_teepo.png",
    "game://ui/portrait_rei.png",
    "game://ui/portrait_momo.png",
    "game://ui/portrait_peco.png",
    "game://ui/portrait_ryu.png",
    "game://ui/portrait_nina.png",
    "game://ui/portrait_ryu.png",
    {}, // The mounted portrait set has no Whelp slot. Use the party tag.
}};

struct UiActionRouterState {
    StrView camp_active_tab{"Item"};
    u32 camp_item_category = 0u;
    StrView battle_command_phase{"root"};
    i32 selected_enemy_index = 0;
    i32 selected_gene_index = -1;
    i32 dialogue_choice_index = 0;
    u64 actions_processed = 0u;
};

class UiActionRouter {
public:
    using CampInput = u32 (*)() noexcept;
    using SelectChoice = bool (*)(::core::i64) noexcept;
    CampInput camp_input{};
    SelectChoice select_choice{};
    static constexpr u32 kMaxActionsPerTick = 32u;
    static constexpr u32 kMaxQueuedPulses = 32u;
    static constexpr u32 kCampItemCategoryCount = 5u;

    void SetVanillaMode(bool vanilla) noexcept;
    [[nodiscard]] bool IsVanillaMode() const noexcept { return m_vanilla; }
    void Reset() noexcept;

    // Drains pending EngineUI actions via sdk::PollUiAction; skipped in vanilla mode.
    u32 DrainActions(const sdk::HostServiceTable* services, StrView* battle_command = nullptr);

    // Processes a single UI action event (exposed for deterministic unit testing).
    void HandleAction(const sdk::UiActionEvent& ev, StrView* battle_command = nullptr);

    // Returns the synthetic sdk::kInput* bitmask for this tick and advances the pulse queue.
    [[nodiscard]] u32 ConsumeSyntheticInputMask() noexcept;

    [[nodiscard]] const UiActionRouterState& State() const noexcept { return m_state; }

private:
    struct PadPulse {
        u32 mask = 0u;
        u8 frames = 2u;
    };

    void PushPulse(u32 input_mask, u8 frames = 2u);
    void CycleCampTab(i32 delta) noexcept;

    bool m_vanilla = false;
    UiActionRouterState m_state{};
    std::deque<PadPulse> m_pulses{};
};

} // namespace bof3::view
