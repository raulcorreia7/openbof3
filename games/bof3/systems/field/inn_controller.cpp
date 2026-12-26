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
    m_status = "Would you like to rest for the night?";
}

void InnController::Close() noexcept {
    m_mode = InnMode::Closed;
}

u32 InnController::CalculateCost(const InnOffer& offer, const party::PartyRoster& roster) noexcept {
    const u32 members = static_cast<u32>(roster.ActiveCount());
    if (offer.charge_per_member && offer.per_member_cost > 0u) {
        return offer.per_member_cost * (members > 0u ? members : 1u);
    }
    return offer.base_cost;
}

void InnController::RestoreAllMembers(sim::EntityStore& reg, const party::PartyRoster& roster) {
    auto restore = [&](sim::Entity e) {
        if (e == sim::kNullEntity || !reg.valid(e)) return;
        const auto* stats = reg.try_get<party::ResolvedAttributes>(e);
        if (auto* v = reg.try_get<party::Vitals>(e); v != nullptr && stats != nullptr) {
            v->hp = stats->max_hp;
            v->ap = stats->max_ap;
        }
        if (auto* st = reg.try_get<StatusAilments>(e)) st->mask = 0u;
        if (auto* cond = reg.try_get<party::PartyCondition>(e)) cond->fatigue = 0;
    };
    for (const sim::Entity e : roster.active_members) restore(e);
    for (const sim::Entity e : roster.reserve_members) restore(e);
}

InnOutcome InnController::Tick(u32 pressed, sim::EntityStore& reg, const party::PartyRoster& roster,
                               party::Inventory& inventory, sim::EventBus* bus) {
    if (m_mode == InnMode::Closed) return InnOutcome::None;

    if (m_mode == InnMode::Prompt) {
        if ((pressed & (openbof::kInputUp | openbof::kInputDown | openbof::kInputLeft | openbof::kInputRight)) != 0u) {
            m_selected_yes = !m_selected_yes;
            return InnOutcome::None;
        }
        if ((pressed & openbof::kInputCancel) != 0u) {
            m_last_outcome = InnOutcome::Declined;
            m_mode = InnMode::Closed;
            return m_last_outcome;
        }
        if ((pressed & openbof::kInputConfirm) != 0u) {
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
            RestoreAllMembers(reg, roster);
            if (bus != nullptr) {
                bus->Trigger<InnRested>(InnRested{cost});
            }
            m_last_outcome = InnOutcome::Rested;
            m_status = "The party rested well and recovered fully!";
            m_mode = InnMode::Resting;
            return m_last_outcome;
        }
        return InnOutcome::None;
    }

    if (m_mode == InnMode::Resting) {
        m_mode = InnMode::Result;
        return m_last_outcome;
    }

    if (m_mode == InnMode::Result && (pressed & (openbof::kInputConfirm | openbof::kInputCancel)) != 0u) {
        m_mode = InnMode::Closed;
    }
    return m_last_outcome;
}

} // namespace bof3::menu
