#include "inn_controller.hpp"

#include <bof3/rules/systems/post_battle_recovery.hpp>
#include <bof3/rules/systems/stats.hpp>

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

u32 InnController::CalculateCost(const InnOffer& offer, const systems::PartyRoster& roster) noexcept {
    const u32 members = static_cast<u32>(roster.ActiveCount());
    if (offer.charge_per_member && offer.per_member_cost > 0u) {
        return offer.per_member_cost * (members > 0u ? members : 1u);
    }
    return offer.base_cost;
}

void InnController::RestoreAllMembers(entt::registry& reg, const systems::PartyRoster& roster) {
    auto restore = [&](entt::entity e) {
        if (e == entt::null || !reg.valid(e)) return;
        const auto* stats = reg.try_get<systems::ResolvedAttributes>(e);
        if (auto* v = reg.try_get<systems::Vitals>(e); v != nullptr && stats != nullptr) {
            v->hp = stats->max_hp;
            v->ap = stats->max_ap;
        }
        if (auto* st = reg.try_get<StatusAilments>(e)) st->mask = 0u;
        if (auto* cond = reg.try_get<systems::PartyCondition>(e)) cond->fatigue = 0;
    };
    for (const entt::entity e : roster.active_members) restore(e);
    for (const entt::entity e : roster.reserve_members) restore(e);
}

InnOutcome InnController::Tick(u32 pressed, entt::registry& reg, const systems::PartyRoster& roster,
                               systems::Inventory& inventory, entt::dispatcher* bus) {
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
                bus->trigger(InnRested{cost});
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

void InnController::Render(const ui::RetailUiPresenter& presenter, ui::UiDrawBatch& out,
                           const systems::PartyRoster& roster, const systems::Inventory& inventory, ui::WindowSkin skin,
                           u32 tick, u32 viewport_w, u32 viewport_h) const {
    if (!IsOpen()) return;

    constexpr f32 kFontPx = 10.0f;
    constexpr f32 kCursorPx = 9.0f;
    constexpr f32 kPageCursorPx = 10.0f;
    constexpr f32 kZennyTextPadX = 6.0f;
    constexpr f32 kZennyTextPadY = 3.0f;
    constexpr f32 kBodyTextX = 28.0f;
    constexpr f32 kPromptTextY = 176.0f;
    constexpr f32 kRestingTextY = 184.0f;
    constexpr f32 kResultTextY = 180.0f;
    constexpr f32 kChoiceCursorX = 208.0f;
    constexpr f32 kChoiceYesCursorY = 129.0f;
    constexpr f32 kChoiceNoCursorY = 143.0f;
    constexpr f32 kChoiceTextX = 228.0f;
    constexpr f32 kChoiceYesTextY = 128.0f;
    constexpr f32 kChoiceNoTextY = 142.0f;
    constexpr f32 kPageCursorX = 284.0f;
    constexpr f32 kPageCursorY = 210.0f;
    const ViewportCanvas c = ui::RetailUiPresenter::MakeCanvas(viewport_w, viewport_h);
    const ui::SkinPalette pal = ui::LookupSkinPalette(skin);

    presenter.DrawHeaderBar(out, skin, c, "Inn", ui::kDefaultWindowLayer, viewport_w, viewport_h);
    presenter.DrawWindow(
        out, skin, c,
        {ui::kRetailZennyWindowX, ui::kRetailZennyWindowY, ui::kRetailZennyWindowW, ui::kRetailZennyWindowH},
        ui::kDefaultWindowLayer);
    (void)presenter.DrawText(out, c, ui::kRetailZennyWindowX + kZennyTextPadX, ui::kRetailZennyWindowY + kZennyTextPadY,
                             kFontPx, std::format("{} Z", inventory.currency), pal.accent, ui::kDefaultTextLayer,
                             viewport_w, viewport_h);

    constexpr ui::ChromeRect kBodyRect{20.0f, 168.0f, 280.0f, 56.0f};
    presenter.DrawWindow(out, skin, c, kBodyRect, ui::kDefaultWindowLayer);

    if (m_mode == InnMode::Prompt) {
        const u32 cost = CalculateCost(m_offer, roster);
        (void)presenter.DrawText(out, c, kBodyTextX, kPromptTextY, kFontPx,
                                 std::format("Rest at the Inn for {} Z?", cost), pal.text, ui::kDefaultTextLayer,
                                 viewport_w, viewport_h);

        constexpr ui::ChromeRect kChoiceRect{204.0f, 122.0f, 96.0f, 40.0f};
        presenter.DrawWindow(out, skin, c, kChoiceRect, ui::kDefaultWindowLayer + 2u);
        presenter.DrawHandCursor(out, c, kChoiceCursorX, m_selected_yes ? kChoiceYesCursorY : kChoiceNoCursorY,
                                 kCursorPx, tick, ui::kDefaultCursorLayer + 2u);
        (void)presenter.DrawText(out, c, kChoiceTextX, kChoiceYesTextY, kFontPx, "Yes",
                                 m_selected_yes ? pal.accent : pal.text, ui::kDefaultTextLayer + 2u, viewport_w,
                                 viewport_h);
        (void)presenter.DrawText(out, c, kChoiceTextX, kChoiceNoTextY, kFontPx, "No",
                                 !m_selected_yes ? pal.accent : pal.text, ui::kDefaultTextLayer + 2u, viewport_w,
                                 viewport_h);
    } else if (m_mode == InnMode::Resting) {
        (void)presenter.DrawText(out, c, kBodyTextX, kRestingTextY, kFontPx, "Resting...", pal.accent,
                                 ui::kDefaultTextLayer, viewport_w, viewport_h);
    } else if (m_mode == InnMode::Result) {
        const StrView msg = m_status.empty() ? StrView{"HP and AP fully restored!"} : StrView{m_status};
        (void)presenter.DrawText(out, c, kBodyTextX, kResultTextY, kFontPx, msg, pal.text, ui::kDefaultTextLayer,
                                 viewport_w, viewport_h);
        presenter.DrawPageCursor(out, c, kPageCursorX, kPageCursorY, kPageCursorPx, tick, ui::kDefaultCursorLayer);
    }
}

} // namespace bof3::menu
