#pragma once

// Interactive retail InnController (namespace bof3::menu):
// Prompt -> Resting -> Result state machine with Zenny check, full HP/AP/ailment recovery, and InnRested event.

#include <bof3/rules/components.hpp>
#include <bof3/rules/events.hpp>
#include <bof3/rules/systems/inventory.hpp>
#include <bof3/rules/systems/party.hpp>
#include <bof3/rules/types.hpp>
#include <bof3/ui/retail_ui_presenter.hpp>
#include <openbof/contract.hpp>

#include <entt/entity/registry.hpp>
#include <entt/signal/dispatcher.hpp>

namespace bof3::menu {

using namespace core;

inline constexpr u32 kDefaultInnBaseCost = 40u;

enum class InnMode : u8 {
    Closed = 0,
    Prompt = 1,
    Resting = 2,
    Result = 3,
};

enum class InnOutcome : u8 {
    None = 0,
    Rested = 1,
    Declined = 2,
    InsufficientZenny = 3,
    NoParty = 4,
};

struct InnOffer {
    u32 base_cost = kDefaultInnBaseCost;
    u32 per_member_cost = 0u;
    bool charge_per_member = false;
};

class InnController {
public:
    void Open(const InnOffer& offer) noexcept;
    void Close() noexcept;

    [[nodiscard]] bool IsOpen() const noexcept { return m_mode != InnMode::Closed; }
    [[nodiscard]] InnMode Mode() const noexcept { return m_mode; }
    [[nodiscard]] bool SelectedYes() const noexcept { return m_selected_yes; }
    [[nodiscard]] InnOutcome LastOutcome() const noexcept { return m_last_outcome; }
    [[nodiscard]] u32 LastCostPaid() const noexcept { return m_last_cost_paid; }
    [[nodiscard]] const Str& StatusText() const noexcept { return m_status; }

    [[nodiscard]] static u32 CalculateCost(const InnOffer& offer, const systems::PartyRoster& roster) noexcept;
    static void RestoreAllMembers(entt::registry& reg, const systems::PartyRoster& roster);

    [[nodiscard]] InnOutcome Tick(u32 pressed, entt::registry& reg, const systems::PartyRoster& roster,
                                  systems::Inventory& inventory, entt::dispatcher* bus = nullptr);

    // Renders the retail textured Inn prompt/resting/result windows with Zenny display and white-glove cursor.
    void Render(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out, const systems::PartyRoster& roster,
                const systems::Inventory& inventory, ui::WindowSkin skin, u32 tick, u32 viewport_w = 640u,
                u32 viewport_h = 480u) const;

private:
    InnMode m_mode = InnMode::Closed;
    InnOffer m_offer{};
    bool m_selected_yes = true;
    InnOutcome m_last_outcome = InnOutcome::None;
    u32 m_last_cost_paid = 0u;
    Str m_status{};
};

} // namespace bof3::menu
