#include <bof3/systems/core/rpg_formulas.hpp>

#include "camp_menu_internal.hpp"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <utility>

namespace bof3::menu {
using namespace ::core::literals;
using ::core::StrID;
namespace {

constexpr u32 kCureDefaultApCost = 3u;
constexpr i64 kCureDefaultHeal = 50;
constexpr u32 kWarpDefaultApCost = 8u;
constexpr u32 kEscapeDefaultApCost = 4u;
constexpr u32 kPurifyDefaultApCost = 4u;
constexpr u32 kReviveDefaultApCost = 10u;
constexpr u8 kHolyNeutralRank = 5u;
constexpr i64 kMaxRetailInt = 65535;
constexpr u32 kMaxRetailSpellPower = 255u;
constexpr i64 kReviveHpDivisor = 2;
constexpr usize kFieldMagicRowCount = 5u;
constexpr usize kFieldMagicRowPurify = 3u;
constexpr usize kFieldMagicRowRevive = 4u;
constexpr i64 kDefaultItemHeal = 50;
constexpr StrID kSkillInkKey = "item.skill_ink"_id;

[[nodiscard]] bool ContainsInsensitive(StrView hay, StrView needle) noexcept {
    if (needle.empty() || hay.size() < needle.size()) return false;
    for (usize i = 0u; i + needle.size() <= hay.size(); ++i) {
        bool match = true;
        for (usize j = 0u; j < needle.size(); ++j) {
            const char a = hay[i + j];
            const char b = needle[j];
            const char la = (a >= 'A' && a <= 'Z') ? static_cast<char>(a + ('a' - 'A')) : a;
            const char lb = (b >= 'A' && b <= 'Z') ? static_cast<char>(b + ('a' - 'A')) : b;
            if (la != lb) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

i64 ApplyFieldCure(party::PartyRoster& roster, CharacterId target, i64 heal_power) noexcept {
    auto* ch = roster.Find(target);
    if (ch == nullptr) return 0;
    const i64 max_hp = ch->stats.max_hp > 0 ? ch->stats.max_hp : ch->vitals.hp + heal_power;
    const i64 before = ch->vitals.hp;
    ch->vitals.hp = std::min(max_hp, ch->vitals.hp + std::max<i64>(1, heal_power));
    return ch->vitals.hp - before;
}

[[nodiscard]] CharacterId FindMostInjuredLiving(const party::PartyRoster& roster) noexcept {
    CharacterId best = kInvalidCharacterId;
    f64 worst_ratio = 1.0;
    for (const CharacterId id : roster.active_members) {
        const auto* ch = roster.Find(id);
        if (ch == nullptr || ch->vitals.hp <= 0 || ch->stats.max_hp <= 0) continue;
        const f64 ratio = static_cast<f64>(ch->vitals.hp) / static_cast<f64>(ch->stats.max_hp);
        if (ratio < worst_ratio) {
            worst_ratio = ratio;
            best = id;
        }
    }
    return best;
}

[[nodiscard]] CharacterId PickFieldHealTarget(const CampMenuBindings& bindings, CharacterId caster,
                                              bool prefer_ko) noexcept {
    if (bindings.roster == nullptr) return caster;
    CharacterId best = caster;
    f64 worst_ratio = 2.0;
    for (const CharacterId m : bindings.roster->active_members) {
        const auto* ch = bindings.roster->Find(m);
        if (ch == nullptr) continue;
        if (prefer_ko && ch->vitals.hp <= 0) return m;
        if (!prefer_ko && ch->vitals.hp > 0) {
            const f64 max_hp = static_cast<f64>(std::max<i64>(1, ch->stats.max_hp));
            const f64 ratio = static_cast<f64>(ch->vitals.hp) / max_hp;
            if (ratio < worst_ratio) {
                worst_ratio = ratio;
                best = m;
            }
        }
    }
    return best;
}

[[nodiscard]] bool IsFieldHealAbility(const Ability& ab) noexcept {
    constexpr u32 kAbilityFlagHeal = 1u << 0u;
    constexpr u32 kAbilityHeal = 70u;
    constexpr u32 kAbilityVigor = 74u;
    constexpr u32 kAbilityCure = 168u;
    constexpr u32 kAbilityHealSkill = 174u;
    constexpr u32 kAbilityVigorSkill = 178u;
    if ((ab.flags & kAbilityFlagHeal) != 0u) return true;
    return (ab.id >= kAbilityHeal && ab.id <= kAbilityVigor) || ab.id == kAbilityCure ||
           (ab.id >= kAbilityHealSkill && ab.id <= kAbilityVigorSkill);
}

[[nodiscard]] i64 ComputeFieldCurePower(const party::PartyRoster* roster, CharacterId caster,
                                        const GameContent* content) noexcept {
    i64 caster_int = 0;
    if (roster != nullptr) {
        if (const auto* ch = roster->Find(caster)) {
            caster_int = std::max<i64>(0, ch->stats.intelligence);
        }
    }
    if (content != nullptr) {
        for (const auto& ab : content->abilities) {
            if (IsFieldHealAbility(ab)) {
                if (ab.power > kMaxRetailSpellPower || caster_int > kMaxRetailInt) {
                    constexpr i64 kHealDivisor = 100;
                    const i64 pwr = std::max<i64>(1, static_cast<i64>(ab.power));
                    return std::max<i64>(1, (pwr * (caster_int + kHealDivisor)) / kHealDivisor);
                }
                const auto pwr = static_cast<u8>(std::max<u32>(1u, ab.power));
                return std::max<i64>(
                    1, std::abs(CalculateHealAmount(pwr, static_cast<u16>(caster_int), kHolyNeutralRank)));
            }
        }
    }
    return kCureDefaultHeal;
}

[[nodiscard]] CharacterId PickFieldStatusTarget(const CampMenuBindings& bindings, CharacterId caster) noexcept {
    if (bindings.roster == nullptr) return caster;
    for (const CharacterId m : bindings.roster->active_members) {
        const auto* ch = bindings.roster->Find(m);
        if (ch != nullptr && ch->ailments.mask != 0u) return m;
    }
    return caster;
}

} // namespace

namespace internal {

ConsumableKind ClassifyConsumable(const Item* item) noexcept {
    if (item == nullptr) return ConsumableKind::HpHeal;
    const StrView name = item->name;
    if (ContainsInsensitive(name, "ammonia") || ContainsInsensitive(name, "revive") ||
        ContainsInsensitive(name, "phoenix") || ContainsInsensitive(name, "smelling")) {
        return ConsumableKind::Revive;
    }
    if (ContainsInsensitive(name, "elixir")) return ConsumableKind::Elixir;
    if (ContainsInsensitive(name, "panacea") || ContainsInsensitive(name, "antidote") ||
        ContainsInsensitive(name, "remedy") || ContainsInsensitive(name, "eye drop") ||
        ContainsInsensitive(name, "purify")) {
        return ConsumableKind::Antidote;
    }
    if (ContainsInsensitive(name, "wisdom") || ContainsInsensitive(name, "ether") ||
        ContainsInsensitive(name, "spirit") || ContainsInsensitive(name, "magic shard")) {
        return ConsumableKind::ApRestore;
    }
    return ConsumableKind::HpHeal;
}

bool ApplyConsumableToMember(party::Character& ch, const Item* item, Str& out_status) {
    const ConsumableKind kind = ClassifyConsumable(item);
    const i64 mag = (item != nullptr && item->magnitude > 0u) ? static_cast<i64>(item->magnitude) : kDefaultItemHeal;
    const i64 max_hp = ch.stats.max_hp > 0 ? ch.stats.max_hp : ch.vitals.hp + mag;
    const i64 max_ap = ch.stats.max_ap > 0 ? ch.stats.max_ap : ch.vitals.ap + mag;
    if (kind == ConsumableKind::Revive) {
        if (ch.vitals.hp > 0) {
            out_status = "Target is already conscious.";
            return false;
        }
        const i64 revive_hp =
            (item != nullptr && item->magnitude > 0u) ? static_cast<i64>(item->magnitude) : (max_hp / kReviveHpDivisor);
        ch.vitals.hp = std::min(max_hp, std::max<i64>(1, revive_hp));
        out_status = item != nullptr ? std::format("Revived with {}.", item->name) : Str{"Revived target."};
        return true;
    }
    if (ch.vitals.hp <= 0) {
        out_status = "Cannot use on KO'd ally.";
        return false;
    }
    if (kind == ConsumableKind::ApRestore) {
        ch.vitals.ap = std::min(max_ap, ch.vitals.ap + mag);
        out_status = item != nullptr ? std::format("Used {} (+AP).", item->name) : Str{"Restored AP."};
        return true;
    }
    if (kind == ConsumableKind::Antidote) {
        ch.ailments.mask = 0u;
        ch.condition.status_mask = party::kStatusNone;
        if (item != nullptr && item->magnitude > 0u) {
            ch.vitals.hp = std::min(max_hp, ch.vitals.hp + mag);
        }
        out_status = item != nullptr ? std::format("Used {} (Cured).", item->name) : Str{"Cured ailments."};
        return true;
    }
    if (kind == ConsumableKind::Elixir) {
        ch.vitals.hp = std::min(max_hp, ch.vitals.hp + mag);
        ch.vitals.ap = std::min(max_ap, ch.vitals.ap + mag);
        ch.ailments.mask = 0u;
        ch.condition.status_mask = party::kStatusNone;
        out_status = item != nullptr ? std::format("Used {}.", item->name) : Str{"Fully restored."};
        return true;
    }
    ch.vitals.hp = std::min(max_hp, ch.vitals.hp + mag);
    out_status = item != nullptr ? std::format("Used {}.", item->name) : Str{"Used item."};
    return true;
}

} // namespace internal

FieldMagicRequest CampMenu::CastFieldMagic(FieldMagicKind kind, u32 ap_cost, i64 heal_power, CharacterId caster,
                                           CharacterId target, CampMenuBindings& bindings) {
    FieldMagicRequest req{};
    if (bindings.roster == nullptr) return req;
    auto* caster_ch = bindings.roster->Find(caster);
    if (caster_ch == nullptr) return req;
    if (std::cmp_less(caster_ch->vitals.ap, ap_cost)) {
        m_status = "Not enough AP.";
        return req;
    }
    if (kind == FieldMagicKind::Escape && !bindings.in_dungeon) {
        m_status = "Escape only works inside dungeons.";
        return req;
    }

    caster_ch->vitals.ap -= static_cast<i64>(ap_cost);
    req.kind = kind;
    req.caster = caster;
    req.target = target.Valid() ? target : caster;

    if (kind == FieldMagicKind::Cure) {
        req.amount_healed = ApplyFieldCure(*bindings.roster, req.target, heal_power);
        m_status = std::format("Restored {} HP.", req.amount_healed);
    } else if (kind == FieldMagicKind::Purify) {
        if (auto* target_ch = bindings.roster->Find(req.target)) {
            target_ch->ailments.mask = 0u;
            target_ch->condition.status_mask = party::kStatusNone;
        }
        m_status = "Cured status ailments.";
    } else if (kind == FieldMagicKind::Revive) {
        if (auto* target_ch = bindings.roster->Find(req.target); target_ch != nullptr && target_ch->vitals.hp <= 0) {
            const i64 max_hp = target_ch->stats.max_hp > 0 ? target_ch->stats.max_hp : std::max<i64>(2, heal_power);
            target_ch->vitals.hp = std::max<i64>(1, max_hp / kReviveHpDivisor);
            req.amount_healed = target_ch->vitals.hp;
            m_status = std::format("Revived with {} HP.", target_ch->vitals.hp);
        } else {
            m_status = "Target is already conscious.";
        }
    } else if (kind == FieldMagicKind::Warp) {
        m_status = "Warping to destination.";
    } else if (kind == FieldMagicKind::Escape) {
        m_status = "Escaping from dungeon.";
    }

    m_last_magic = req;
    return req;
}

bool CampMenu::TransferSkillNote(party::PartyRoster& roster, party::Inventory& inventory, CharacterId donor,
                                 CharacterId recipient, u32 skill_id, bool free_skill_notes) {
    if (!donor.Valid() || !recipient.Valid() || donor == recipient) return false;
    const auto* donor_ch = roster.Find(donor);
    auto* recipient_ch = roster.Find(recipient);
    if (donor_ch == nullptr || recipient_ch == nullptr) return false;
    if (!donor_ch->progression.HasAnySkill(skill_id) || recipient_ch->progression.HasAnySkill(skill_id)) return false;

    if (!free_skill_notes) {
        if (!party::RemoveStack(inventory, kSkillInkKey, 1)) return false;
    }
    if (donor_ch->progression.HasEnemySkill(skill_id)) {
        return recipient_ch->progression.AddEnemySkill(skill_id);
    }
    return recipient_ch->progression.AddAbility(skill_id);
}

bool CampMenu::QuickHeal(CampMenuBindings& bindings) {
    if (bindings.roster == nullptr || bindings.inventory == nullptr) return false;
    const CharacterId target = FindMostInjuredLiving(*bindings.roster);
    if (!target.Valid()) {
        m_status = "Party is healthy.";
        return false;
    }
    auto* ch = bindings.roster->Find(target);
    if (ch == nullptr) return false;
    for (const auto& stack : bindings.inventory->stacks) {
        if (stack.quantity <= 0) continue;
        const Item* item = FindItemByStackId(bindings.content, stack.item_id);
        if (item != nullptr && item->category != internal::kCategoryConsumable) continue;
        if (internal::ClassifyConsumable(item) != internal::ConsumableKind::HpHeal) continue;
        if (party::RemoveStack(*bindings.inventory, stack.item_id, 1)) {
            return internal::ApplyConsumableToMember(*ch, item, m_status);
        }
    }
    m_status = "No healing items.";
    return false;
}

CampMenuResult CampMenu::TickMagic(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    if ((repeated & sdk::kInputUp) != 0u) m_row = (m_row + kFieldMagicRowCount - 1u) % kFieldMagicRowCount;
    if ((repeated & sdk::kInputDown) != 0u) m_row = (m_row + 1u) % kFieldMagicRowCount;
    if ((pressed & sdk::kInputConfirm) != 0u) {
        const CharacterId caster = ActiveMember(bindings);
        if (m_row == 0u) {
            const CharacterId target = PickFieldHealTarget(bindings, caster, false);
            const i64 power = ComputeFieldCurePower(bindings.roster, caster, bindings.content);
            (void)CastFieldMagic(FieldMagicKind::Cure, kCureDefaultApCost, power, caster, target, bindings);
        } else if (m_row == 1u) {
            const FieldMagicRequest r =
                CastFieldMagic(FieldMagicKind::Warp, kWarpDefaultApCost, 0, caster, caster, bindings);
            if (r.kind == FieldMagicKind::Warp) {
                m_open = false;
                return CampMenuResult::WarpRequested;
            }
        } else if (m_row == 2u) {
            const FieldMagicRequest r =
                CastFieldMagic(FieldMagicKind::Escape, kEscapeDefaultApCost, 0, caster, caster, bindings);
            if (r.kind == FieldMagicKind::Escape) {
                m_open = false;
                return CampMenuResult::EscapeRequested;
            }
        } else if (m_row == kFieldMagicRowPurify) {
            const CharacterId target = PickFieldStatusTarget(bindings, caster);
            (void)CastFieldMagic(FieldMagicKind::Purify, kPurifyDefaultApCost, 0, caster, target, bindings);
        } else if (m_row == kFieldMagicRowRevive) {
            const CharacterId target = PickFieldHealTarget(bindings, caster, true);
            (void)CastFieldMagic(FieldMagicKind::Revive, kReviveDefaultApCost, 0, caster, target, bindings);
        }
    }
    return CampMenuResult::Active;
}

} // namespace bof3::menu
