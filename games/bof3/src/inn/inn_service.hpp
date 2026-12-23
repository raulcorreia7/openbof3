#pragma once

#include <bof3/components.hpp>
#include <bof3/events.hpp>
#include <bof3/systems/inventory.hpp>
#include <bof3/systems/party.hpp>
#include <bof3/types.hpp>

#include "menu/window_chrome.hpp"

#include <entt/entity/registry.hpp>
#include <entt/signal/dispatcher.hpp>

namespace bof3 {

using namespace core;

enum class InnOutcome : u8 {
    Rested = 0,
    InsufficientZenny,
    NoParty,
};

inline constexpr u32 kDefaultInnBaseCost = 40u;

struct InnOffer {
    u32 base_cost = kDefaultInnBaseCost;
    u32 per_member_cost = 0u;
    bool charge_per_member = false;
};

// Inn rest service: quotes cost, checks zenny, restores HP/AP/ailments/fatigue, emits InnRested.
class InnService {
public:
    [[nodiscard]] static u32 CalculateCost(const InnOffer& offer, const systems::PartyRoster& roster) noexcept;
    [[nodiscard]] static InnOutcome Rest(entt::registry& reg, const systems::PartyRoster& roster,
                                         systems::Inventory& inventory, const InnOffer& offer,
                                         entt::dispatcher* bus = nullptr, u32* out_cost = nullptr);
    static void RestoreAllMembers(entt::registry& reg, const systems::PartyRoster& roster);

    static void RenderPrompt(ChromeDrawBuffer& out, WindowSkin skin, const ViewportCanvas& canvas, u32 cost,
                             i64 held_zenny);
};

} // namespace bof3
