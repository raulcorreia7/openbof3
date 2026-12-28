#pragma once

// Interactive retail InnController (namespace bof3::menu):
// Prompt -> Resting -> Result state machine with Zenny check, full HP/AP/ailment recovery, and InnRested event.

#include <bof3/assets/schema/types.hpp>
#include <bof3/systems/core/events.hpp>
#include <bof3/systems/core/types.hpp>
#include <bof3/systems/party/inventory.hpp>
#include <bof3/systems/party/party.hpp>
#include <engine/sim/event_bus.hpp>

#include <sdk/contract.hpp>

namespace bof3::menu {

using ::core::Str;
using ::core::u32;
using ::core::u8;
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
    static constexpr u32 kRestTransitionTicks = 30u;

    void Open(const InnOffer& offer) noexcept;
    void Close() noexcept;

    [[nodiscard]] bool IsOpen() const noexcept { return m_mode != InnMode::Closed; }
    [[nodiscard]] InnMode Mode() const noexcept { return m_mode; }
    [[nodiscard]] bool SelectedYes() const noexcept { return m_selected_yes; }
    [[nodiscard]] InnOutcome LastOutcome() const noexcept { return m_last_outcome; }
    [[nodiscard]] u32 LastCostPaid() const noexcept { return m_last_cost_paid; }
    [[nodiscard]] u32 RestTicksRemaining() const noexcept { return m_rest_ticks_remaining; }
    [[nodiscard]] const Str& StatusText() const noexcept { return m_status; }

    [[nodiscard]] static u32 CalculateCost(const InnOffer& offer, const party::PartyRoster& roster) noexcept;
    static void RestoreAllMembers(party::PartyRoster& roster);

    [[nodiscard]] InnOutcome Tick(u32 repeated, u32 pressed, party::PartyRoster& roster, party::Inventory& inventory,
                                  sim::EventBus* bus = nullptr);
    [[nodiscard]] InnOutcome Tick(u32 pressed, party::PartyRoster& roster, party::Inventory& inventory,
                                  sim::EventBus* bus = nullptr) {
        return Tick(pressed, pressed, roster, inventory, bus);
    }

    [[nodiscard]] const InnOffer& Offer() const noexcept { return m_offer; }

private:
    InnMode m_mode = InnMode::Closed;
    InnOffer m_offer{};
    bool m_selected_yes = true;
    InnOutcome m_last_outcome = InnOutcome::None;
    u32 m_last_cost_paid = 0u;
    u32 m_rest_ticks_remaining = 0u;
    Str m_status{};
};

} // namespace bof3::menu
