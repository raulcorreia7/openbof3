#include "inn_controller.hpp"

#include <bof3/systems/core/dispatch_table.hpp>
#include <bof3/systems/party/post_battle_recovery.hpp>
#include <bof3/systems/party/stats.hpp>

#include <array>
#include <format>
#include <utility>

namespace bof3::menu {
namespace {
constexpr usize kInnModeCount = 6u;
} // namespace

void InnController::Open(const InnOffer& offer) noexcept {
    m_offer = offer;
    m_mode = InnMode::Prompt;
    m_selected_yes = true;
    m_save_prompt_yes = true;
    m_save_slot = 1u;
    m_save_port_index = 0u;
    m_last_outcome = InnOutcome::None;
    m_last_cost_paid = 0u;
    m_rest_ticks_remaining = 0u;
    m_status = "Would you like to rest for the night?";
}

void InnController::OpenSavePrompt() noexcept {
    m_mode = InnMode::SavePrompt;
    m_save_prompt_yes = true;
    m_last_outcome = InnOutcome::None;
    m_status = "Record your progress in the diary?";
}

void InnController::Close() noexcept {
    m_mode = InnMode::Closed;
    m_rest_ticks_remaining = 0u;
}

u32 InnController::CalculateCost(const InnOffer& offer, const party::PartyRoster& roster) noexcept {
    const u32 members = static_cast<u32>(roster.ActiveCount());
    if (offer.charge_per_member && offer.per_member_cost > 0u) {
        return offer.per_member_cost * (members > 0u ? members : 1u);
    }
    return offer.base_cost;
}

void InnController::RestoreAllMembers(party::PartyRoster& roster) {
    auto restore = [&](CharacterId id) {
        auto* ch = roster.Find(id);
        if (ch == nullptr) return;
        ch->vitals.hp = ch->stats.max_hp;
        ch->vitals.ap = ch->stats.max_ap;
        ch->ailments.mask = 0u;
        ch->condition.status_mask = party::kStatusNone;
        ch->condition.fatigue = 0;
    };
    for (const CharacterId id : roster.active_members) restore(id);
    for (const CharacterId id : roster.reserve_members) restore(id);
}

InnOutcome InnController::Tick(u32 repeated, u32 pressed, party::PartyRoster& roster, party::Inventory& inventory,
                               sim::EventBus* bus) {
    struct InnTickCtx {
        InnController* self = nullptr;
        u32 repeated = 0u;
        u32 pressed = 0u;
        party::PartyRoster* roster = nullptr;
        party::Inventory* inventory = nullptr;
        sim::EventBus* bus = nullptr;
        InnOutcome outcome = InnOutcome::None;
    };
    using InnModeHandler = void (*)(InnTickCtx&);
    constexpr std::array<InnModeHandler, kInnModeCount> kModeHandlers{{
        nullptr,
        [](InnTickCtx& c) {
            auto& self = *c.self;
            if ((c.repeated & (sdk::kInputUp | sdk::kInputDown | sdk::kInputLeft | sdk::kInputRight)) != 0u) {
                self.m_selected_yes = !self.m_selected_yes;
                c.outcome = InnOutcome::None;
                return;
            }
            if ((c.pressed & sdk::kInputCancel) != 0u) {
                self.m_last_outcome = InnOutcome::Declined;
                self.m_mode = InnMode::Closed;
                c.outcome = self.m_last_outcome;
                return;
            }
            if ((c.pressed & sdk::kInputConfirm) == 0u) {
                c.outcome = InnOutcome::None;
                return;
            }
            if (!self.m_selected_yes) {
                self.m_last_outcome = InnOutcome::Declined;
                self.m_mode = InnMode::Closed;
                c.outcome = self.m_last_outcome;
                return;
            }
            if (c.roster->TotalCount() == 0u) {
                self.m_last_outcome = InnOutcome::NoParty;
                self.m_status = "No party members present.";
                self.m_mode = InnMode::Result;
                c.outcome = self.m_last_outcome;
                return;
            }
            const u32 cost = CalculateCost(self.m_offer, *c.roster);
            if (std::cmp_less(c.inventory->currency, cost)) {
                self.m_last_outcome = InnOutcome::InsufficientZenny;
                self.m_status = std::format("Not enough Zenny ({} Z required).", cost);
                self.m_mode = InnMode::Result;
                c.outcome = self.m_last_outcome;
                return;
            }
            c.inventory->currency -= static_cast<i64>(cost);
            self.m_last_cost_paid = cost;
            RestoreAllMembers(*c.roster);
            if (c.bus != nullptr) {
                c.bus->Trigger<InnRested>(InnRested{cost});
            }
            self.m_last_outcome = InnOutcome::Rested;
            self.m_status = "The party rested well and recovered fully!";
            self.m_rest_ticks_remaining = kRestTransitionTicks;
            self.m_mode = InnMode::Resting;
            c.outcome = self.m_last_outcome;
        },
        [](InnTickCtx& c) {
            auto& self = *c.self;
            if ((c.pressed & (sdk::kInputConfirm | sdk::kInputCancel)) != 0u || self.m_rest_ticks_remaining <= 1u) {
                self.m_rest_ticks_remaining = 0u;
                self.m_mode = InnMode::Result;
            } else {
                --self.m_rest_ticks_remaining;
            }
            c.outcome = self.m_last_outcome;
        },
        [](InnTickCtx& c) {
            auto& self = *c.self;
            if ((c.pressed & (sdk::kInputConfirm | sdk::kInputCancel)) != 0u) {
                if (self.m_offer.offer_save && self.m_last_outcome == InnOutcome::Rested) {
                    self.m_save_prompt_yes = true;
                    self.m_mode = InnMode::SavePrompt;
                    self.m_status = "Record your progress in the diary?";
                } else {
                    self.m_mode = InnMode::Closed;
                }
            }
            c.outcome = self.m_last_outcome;
        },
        [](InnTickCtx& c) {
            auto& self = *c.self;
            if ((c.repeated & (sdk::kInputUp | sdk::kInputDown | sdk::kInputLeft | sdk::kInputRight)) != 0u) {
                self.m_save_prompt_yes = !self.m_save_prompt_yes;
                c.outcome = InnOutcome::None;
                return;
            }
            if ((c.pressed & sdk::kInputCancel) != 0u) {
                self.m_mode = InnMode::Closed;
                c.outcome = self.m_last_outcome;
                return;
            }
            if ((c.pressed & sdk::kInputConfirm) != 0u) {
                if (self.m_save_prompt_yes) {
                    self.m_mode = InnMode::SaveSlot;
                    self.m_status =
                        std::format("Save to Slot {} (Port {})?", self.m_save_slot, self.m_save_port_index + 1u);
                } else {
                    self.m_mode = InnMode::Closed;
                }
            }
            c.outcome = InnOutcome::None;
        },
        [](InnTickCtx& c) {
            auto& self = *c.self;
            if ((c.repeated & sdk::kInputUp) != 0u) {
                self.m_save_slot = self.m_save_slot == 1u ? kSaveSlotCount : (self.m_save_slot - 1u);
                self.m_status =
                    std::format("Save to Slot {} (Port {})?", self.m_save_slot, self.m_save_port_index + 1u);
            } else if ((c.repeated & sdk::kInputDown) != 0u) {
                self.m_save_slot = self.m_save_slot >= kSaveSlotCount ? 1u : (self.m_save_slot + 1u);
                self.m_status =
                    std::format("Save to Slot {} (Port {})?", self.m_save_slot, self.m_save_port_index + 1u);
            } else if ((c.pressed & (sdk::kInputLeft | sdk::kInputRight)) != 0u) {
                self.m_save_port_index = self.m_save_port_index == 0u ? 1u : 0u;
                self.m_status =
                    std::format("Save to Slot {} (Port {})?", self.m_save_slot, self.m_save_port_index + 1u);
            } else if ((c.pressed & sdk::kInputCancel) != 0u) {
                self.m_mode = InnMode::SavePrompt;
                self.m_status = "Record your progress in the diary?";
            } else if ((c.pressed & sdk::kInputConfirm) != 0u) {
                self.m_last_outcome = InnOutcome::SaveRequested;
                self.m_mode = InnMode::Closed;
                self.m_status =
                    std::format("Saved to Slot {} (Port {}).", self.m_save_slot, self.m_save_port_index + 1u);
                c.outcome = InnOutcome::SaveRequested;
                return;
            }
            c.outcome = InnOutcome::None;
        },
    }};
    InnTickCtx ctx{
        .self = this,
        .repeated = repeated,
        .pressed = pressed,
        .roster = &roster,
        .inventory = &inventory,
        .bus = bus,
        .outcome = InnOutcome::None,
    };
    (void)DispatchByteFrom(kModeHandlers, 0u, static_cast<usize>(m_mode), ctx);
    return ctx.outcome;
}

} // namespace bof3::menu
