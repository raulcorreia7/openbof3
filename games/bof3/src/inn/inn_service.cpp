#include "inn/inn_service.hpp"

#include <bof3/systems/post_battle_recovery.hpp>

#include <format>
#include <utility>

namespace bof3 {
namespace {

constexpr ChromeRect kPromptRect{56.0f, 82.0f, 208.0f, 64.0f};
constexpr u32 kPromptWindowLayer = 24u;
constexpr f32 kPromptTextX = 68.0f;
constexpr f32 kPromptTitleY = 92.0f;
constexpr f32 kPromptTitleFontPx = 10.0f;
constexpr f32 kPromptCostY = 110.0f;
constexpr f32 kPromptCostFontPx = 9.0f;
constexpr u32 kPromptTextLayer = 26u;
constexpr openbof::ColorRGBA kInsufficientColor{0.96f, 0.36f, 0.36f, 1.0f};

void RestoreMember(entt::registry& reg, entt::entity entity) {
    if (entity == entt::null || !reg.valid(entity)) return;
    if (reg.all_of<systems::PartyCondition, systems::Vitals>(entity)) {
        (void)systems::ApplyRecoveryToEntity(reg, entity, systems::RecoveryMode::Full);
    } else if (auto* vit = reg.try_get<systems::Vitals>(entity)) {
        (void)systems::ResolveDirtyStats(reg);
        if (const auto* res = reg.try_get<systems::ResolvedAttributes>(entity)) {
            vit->hp = res->max_hp;
            vit->ap = res->max_ap;
        }
    }
    if (auto* ail = reg.try_get<StatusAilments>(entity)) {
        ail->mask = 0u;
        ail->turns.fill(0u);
    }
}

} // namespace

u32 InnService::CalculateCost(const InnOffer& offer, const systems::PartyRoster& roster) noexcept {
    if (!offer.charge_per_member) return offer.base_cost;
    const u32 members = static_cast<u32>(roster.ActiveCount());
    return offer.base_cost + offer.per_member_cost * members;
}

void InnService::RestoreAllMembers(entt::registry& reg, const systems::PartyRoster& roster) {
    for (const entt::entity e : roster.active_members) RestoreMember(reg, e);
    for (const entt::entity e : roster.reserve_members) RestoreMember(reg, e);
}

InnOutcome InnService::Rest(entt::registry& reg, const systems::PartyRoster& roster, systems::Inventory& inventory,
                            const InnOffer& offer, entt::dispatcher* bus, u32* out_cost) {
    if (roster.TotalCount() == 0u) return InnOutcome::NoParty;
    const u32 cost = CalculateCost(offer, roster);
    if (out_cost != nullptr) *out_cost = cost;
    if (std::cmp_less(inventory.currency, cost)) return InnOutcome::InsufficientZenny;
    inventory.currency -= static_cast<i64>(cost);
    RestoreAllMembers(reg, roster);
    if (bus != nullptr) {
        bus->trigger(InnRested{cost});
    }
    return InnOutcome::Rested;
}

void InnService::RenderPrompt(ChromeDrawBuffer& out, WindowSkin skin, const ViewportCanvas& canvas, u32 cost,
                              i64 held_zenny) {
    const SkinPalette pal = LookupSkinPalette(skin);
    DrawChromeWindow(out, skin, canvas, kPromptRect, kPromptWindowLayer);
    DrawChromeText(out, canvas, kPromptTextX, kPromptTitleY, kPromptTitleFontPx, "Stay at the inn?", pal.accent,
                   kPromptTextLayer);
    DrawChromeText(out, canvas, kPromptTextX, kPromptCostY, kPromptCostFontPx,
                   std::format("Cost: {}z  (Held: {}z)", cost, held_zenny),
                   std::cmp_greater_equal(held_zenny, cost) ? pal.text : kInsufficientColor, kPromptTextLayer);
}

} // namespace bof3
