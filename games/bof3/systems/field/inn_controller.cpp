#include "inn_controller.hpp"

#include <bof3/systems/party/post_battle_recovery.hpp>
#include <bof3/systems/party/stats.hpp>

#include <format>
#include <utility>

namespace bof3::menu {

void InnController::Open(const InnOffer& offer) noexcept {
    m_offer = offer;
    m_mode = InnMode::Prompt;
    m_selected_yes = true;
    m_last_outcome = InnOutcome::None;
    m_last_cost_paid = 0u;
    m_rest_ticks_remaining = 0u;
    m_status = "Would you like to rest for the night?";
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
    if (m_mode == InnMode::Closed) return InnOutcome::None;

    if (m_mode == InnMode::Prompt) {
        if ((repeated & (sdk::kInputUp | sdk::kInputDown | sdk::kInputLeft | sdk::kInputRight)) != 0u) {
            m_selected_yes = !m_selected_yes;
            return InnOutcome::None;
        }
        if ((pressed & sdk::kInputCancel) != 0u) {
            m_last_outcome = InnOutcome::Declined;
            m_mode = InnMode::Closed;
            return m_last_outcome;
        }
        if ((pressed & sdk::kInputConfirm) != 0u) {
            if (!m_selected_yes) {
                m_last_outcome = InnOutcome::Declined;
                m_mode = InnMode::Closed;
                return m_last_outcome;
            }
            if (roster.TotalCount() == 0u) {
                m_last_outcome = InnOutcome::NoParty;
                m_status = "No party members present.";
                m_mode = InnMode::Result;
                return m_last_outcome;
            }
            const u32 cost = CalculateCost(m_offer, roster);
            if (std::cmp_less(inventory.currency, cost)) {
                m_last_outcome = InnOutcome::InsufficientZenny;
                m_status = std::format("Not enough Zenny ({} Z required).", cost);
                m_mode = InnMode::Result;
                return m_last_outcome;
            }
            inventory.currency -= static_cast<i64>(cost);
            m_last_cost_paid = cost;
            RestoreAllMembers(roster);
            if (bus != nullptr) {
                bus->Trigger<InnRested>(InnRested{cost});
            }
            m_last_outcome = InnOutcome::Rested;
            m_status = "The party rested well and recovered fully!";
            m_rest_ticks_remaining = kRestTransitionTicks;
            m_mode = InnMode::Resting;
            return m_last_outcome;
        }
        return InnOutcome::None;
    }

    if (m_mode == InnMode::Resting) {
        if ((pressed & (sdk::kInputConfirm | sdk::kInputCancel)) != 0u || m_rest_ticks_remaining <= 1u) {
            m_rest_ticks_remaining = 0u;
            m_mode = InnMode::Result;
        } else {
            --m_rest_ticks_remaining;
        }
        return m_last_outcome;
    }

    if (m_mode == InnMode::Result && (pressed & (sdk::kInputConfirm | sdk::kInputCancel)) != 0u) {
        m_mode = InnMode::Closed;
    }
    return m_last_outcome;
}

} // namespace bof3::menu
