#include <bof3/systems/core/rpg_formulas.hpp>

#include "camp_menu_internal.hpp"

#include <algorithm>
#include <array>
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
constexpr u32 kRejuvenateApCost = 6u;
constexpr u32 kRestoreApCost = 10u;
constexpr u32 kVitalizeApCost = 6u;
constexpr u32 kVigorApCost = 16u;
constexpr u32 kRemedyApCost = 6u;
constexpr u32 kFullCureApCost = 9u;
constexpr u8 kHolyNeutralRank = 5u;
constexpr i64 kMaxRetailInt = 65535;
constexpr u32 kMaxRetailSpellPower = 255u;
constexpr i64 kReviveHpDivisor = 2;
constexpr i64 kDefaultItemHeal = 50;
constexpr StrID kLegacySkillInkKey = "item.skill_ink"_id;
constexpr u16 kDefaultWorldAreaId = 16u;

// Retail BOF3 field-usable ability IDs (include/game/ability.h & menu_camp_screen.c).
constexpr u32 kAbilityAstralWarp = 17u;
constexpr u32 kAbilityHeal = 70u;
constexpr u32 kAbilityRejuvenate = 71u;
constexpr u32 kAbilityRestore = 72u;
constexpr u32 kAbilityVitalize = 73u;
constexpr u32 kAbilityVigor = 74u;
constexpr u32 kAbilityPurify = 75u;
constexpr u32 kAbilityRaiseDead = 76u;
constexpr u32 kAbilityEscape = 77u;
constexpr u32 kAbilityRemedy = 115u;
constexpr u32 kAbilityCure = 168u;
constexpr u32 kAbilityHealSkill = 174u;
constexpr u32 kAbilityRejuvenateSkill = 175u;
constexpr u32 kAbilityRestoreSkill = 176u;
constexpr u32 kAbilityVitalizeSkill = 177u;
constexpr u32 kAbilityVigorSkill = 178u;
constexpr u32 kAbilityPurifySkill = 179u;
constexpr u32 kAbilityRemedySkill = 180u;
constexpr i64 kRetailIntBase = 100;
constexpr i64 kRetailPercentFull = 100;
constexpr i64 kRetailHealDivisor = 5;
constexpr i64 kRetailRejuvenateScale = 40;
constexpr i64 kRetailVigorScale = 120;

constexpr std::array<WarpDestination, 10u> kDefaultWarpDestinations{{
    {.area_id = 16u, .name = "Yraall Region", .spawn_pos = {12.0f, 0.0f, 12.0f}, .to_world_map = true},
    {.area_id = 3u, .name = "Cedar Woods", .spawn_pos = {12.0f, 0.0f, 12.0f}, .to_world_map = false},
    {.area_id = 13u, .name = "McNeil Village", .spawn_pos = {14.0f, 0.0f, 14.0f}, .to_world_map = false},
    {.area_id = 45u, .name = "Wyndia Region", .spawn_pos = {16.0f, 0.0f, 12.0f}, .to_world_map = true},
    {.area_id = 65u, .name = "Rhapala Region", .spawn_pos = {16.0f, 0.0f, 16.0f}, .to_world_map = true},
    {.area_id = 88u, .name = "Urkan Region", .spawn_pos = {14.0f, 0.0f, 14.0f}, .to_world_map = true},
    {.area_id = 100u, .name = "Wyndia Teleporter", .spawn_pos = {70.0f, 0.0f, 52.0f}, .to_world_map = false},
    {.area_id = 151u, .name = "Kombinat & Dragnier", .spawn_pos = {14.0f, 0.0f, 14.0f}, .to_world_map = true},
    {.area_id = 152u, .name = "Desert of Death", .spawn_pos = {16.0f, 0.0f, 16.0f}, .to_world_map = true},
    {.area_id = 175u, .name = "Fairy Village", .spawn_pos = {67.0f, 0.0f, 22.0f}, .to_world_map = false},
}};

[[nodiscard]] bool ConsumeOneSkillInk(party::Inventory& inventory, bool free_skill_notes) {
    if (free_skill_notes || party::HasVitalItem(inventory, party::VitalItemId::FountainPen)) {
        return true;
    }
    const StrID retail_ink = party::MakeItemStackId(party::kSkillInkCategory, party::kSkillInkId);
    if (party::RemoveStack(inventory, retail_ink, 1)) return true;
    return party::RemoveStack(inventory, kLegacySkillInkKey, 1);
}

[[nodiscard]] u32 ResolveAbilityCost(const GameContent* content, u32 ability_id, u32 fallback_cost) noexcept {
    if (content == nullptr) return fallback_cost;
    for (const auto& ab : content->abilities) {
        if (ab.id == ability_id) return ab.cost;
    }
    return fallback_cost;
}

[[nodiscard]] Opt<FieldMagicSpell> ClassifyKnownFieldSpell(u32 skill_id, i64 caster_int,
                                                           const GameContent* content) noexcept {
    const i64 clamped_int = std::max<i64>(0, caster_int);
    switch (skill_id) {
    case kAbilityHeal:
    case kAbilityHealSkill:
        return FieldMagicSpell{.kind = FieldMagicKind::Cure,
                               .ability_id = skill_id,
                               .ap_cost = ResolveAbilityCost(content, skill_id, kCureDefaultApCost),
                               .heal_power = std::max<i64>(1, (clamped_int + kRetailIntBase) / kRetailHealDivisor),
                               .party_wide = false,
                               .full_heal = false,
                               .cures_status = false,
                               .name = "Heal"};
    case kAbilityRejuvenate:
    case kAbilityRejuvenateSkill:
        return FieldMagicSpell{.kind = FieldMagicKind::Cure,
                               .ability_id = skill_id,
                               .ap_cost = ResolveAbilityCost(content, skill_id, kRejuvenateApCost),
                               .heal_power = std::max<i64>(
                                   1, ((clamped_int + kRetailIntBase) * kRetailRejuvenateScale) / kRetailPercentFull),
                               .party_wide = false,
                               .full_heal = false,
                               .cures_status = false,
                               .name = "Rejuvenate"};
    case kAbilityRestore:
    case kAbilityRestoreSkill:
        return FieldMagicSpell{.kind = FieldMagicKind::Cure,
                               .ability_id = skill_id,
                               .ap_cost = ResolveAbilityCost(content, skill_id, kRestoreApCost),
                               .heal_power = 0,
                               .party_wide = false,
                               .full_heal = true,
                               .cures_status = false,
                               .name = "Restore"};
    case kAbilityVitalize:
    case kAbilityVitalizeSkill:
        return FieldMagicSpell{.kind = FieldMagicKind::Cure,
                               .ability_id = skill_id,
                               .ap_cost = ResolveAbilityCost(content, skill_id, kVitalizeApCost),
                               .heal_power = std::max<i64>(
                                   1, ((clamped_int + kRetailIntBase) * kRetailRejuvenateScale) / kRetailPercentFull),
                               .party_wide = true,
                               .full_heal = false,
                               .cures_status = false,
                               .name = "Vitalize"};
    case kAbilityVigor:
    case kAbilityVigorSkill:
        return FieldMagicSpell{
            .kind = FieldMagicKind::Cure,
            .ability_id = skill_id,
            .ap_cost = ResolveAbilityCost(content, skill_id, kVigorApCost),
            .heal_power = std::max<i64>(1, ((clamped_int + kRetailIntBase) * kRetailVigorScale) / kRetailPercentFull),
            .party_wide = true,
            .full_heal = false,
            .cures_status = false,
            .name = "Vigor"};
    case kAbilityCure:
        return FieldMagicSpell{.kind = FieldMagicKind::Cure,
                               .ability_id = skill_id,
                               .ap_cost = ResolveAbilityCost(content, skill_id, kFullCureApCost),
                               .heal_power = 0,
                               .party_wide = false,
                               .full_heal = true,
                               .cures_status = true,
                               .name = "Cure"};
    case kAbilityPurify:
    case kAbilityPurifySkill:
        return FieldMagicSpell{.kind = FieldMagicKind::Purify,
                               .ability_id = skill_id,
                               .ap_cost = ResolveAbilityCost(content, skill_id, kPurifyDefaultApCost),
                               .heal_power = 0,
                               .party_wide = false,
                               .full_heal = false,
                               .cures_status = true,
                               .name = "Purify"};
    case kAbilityRemedy:
    case kAbilityRemedySkill:
        return FieldMagicSpell{.kind = FieldMagicKind::Purify,
                               .ability_id = skill_id,
                               .ap_cost = ResolveAbilityCost(content, skill_id, kRemedyApCost),
                               .heal_power = 0,
                               .party_wide = false,
                               .full_heal = false,
                               .cures_status = true,
                               .name = "Remedy"};
    case kAbilityRaiseDead:
        return FieldMagicSpell{.kind = FieldMagicKind::Revive,
                               .ability_id = skill_id,
                               .ap_cost = ResolveAbilityCost(content, skill_id, kReviveDefaultApCost),
                               .heal_power = 0,
                               .party_wide = false,
                               .full_heal = false,
                               .cures_status = false,
                               .name = "Raise Dead"};
    case kAbilityAstralWarp:
        return FieldMagicSpell{.kind = FieldMagicKind::Warp,
                               .ability_id = skill_id,
                               .ap_cost = ResolveAbilityCost(content, skill_id, kWarpDefaultApCost),
                               .heal_power = 0,
                               .party_wide = false,
                               .full_heal = false,
                               .cures_status = false,
                               .name = "Warp"};
    case kAbilityEscape:
        return FieldMagicSpell{.kind = FieldMagicKind::Escape,
                               .ability_id = skill_id,
                               .ap_cost = ResolveAbilityCost(content, skill_id, kEscapeDefaultApCost),
                               .heal_power = 0,
                               .party_wide = false,
                               .full_heal = false,
                               .cures_status = false,
                               .name = "Escape"};
    default:
        return std::nullopt;
    }
}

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

i64 ApplyFieldCure(party::PartyRoster& roster, CharacterId target, i64 heal_power, bool full_heal = false,
                   bool cures_status = false) noexcept {
    auto* ch = roster.Find(target);
    if (ch == nullptr || ch->vitals.hp <= 0) return 0;
    const i64 max_hp = ch->stats.max_hp > 0 ? ch->stats.max_hp : ch->vitals.hp + std::max<i64>(1, heal_power);
    const i64 before = ch->vitals.hp;
    if (full_heal) {
        ch->vitals.hp = max_hp;
    } else {
        ch->vitals.hp = std::min(max_hp, ch->vitals.hp + std::max<i64>(1, heal_power));
    }
    if (cures_status) {
        ch->ailments.mask = 0u;
        ch->condition.status_mask = party::kStatusNone;
    }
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

Span<const WarpDestination> CampMenu::DefaultWarpDestinations() noexcept {
    return kDefaultWarpDestinations;
}

std::vector<FieldMagicSpell> CampMenu::CollectKnownFieldSpells(const CampMenuBindings& bindings, CharacterId caster) {
    std::vector<FieldMagicSpell> out{};
    i64 caster_int = 0;
    if (bindings.roster != nullptr) {
        if (const auto* ch = bindings.roster->Find(caster)) {
            caster_int = std::max<i64>(0, ch->stats.intelligence);
            auto try_add = [&](u32 skill_id) {
                if (const auto classified = ClassifyKnownFieldSpell(skill_id, caster_int, bindings.content)) {
                    for (const auto& existing : out) {
                        if (existing.ability_id == classified->ability_id) return;
                    }
                    out.push_back(*classified);
                }
            };
            for (const u32 ab_id : ch->progression.learned_abilities) try_add(ab_id);
            for (const u32 es_id : ch->progression.learned_enemy_skills) try_add(es_id);
        }
    }
    if (!out.empty() || bindings.require_known_spells) return out;

    // Fallback default 5-entry field magic list when no known spells are required or seeded.
    const i64 cure_pwr = ComputeFieldCurePower(bindings.roster, caster, bindings.content);
    out.push_back({FieldMagicKind::Cure, kAbilityHeal, kCureDefaultApCost, cure_pwr, false, false, false, "Cure"});
    out.push_back({FieldMagicKind::Warp, kAbilityAstralWarp, kWarpDefaultApCost, 0, false, false, false, "Warp"});
    out.push_back({FieldMagicKind::Escape, kAbilityEscape, kEscapeDefaultApCost, 0, false, false, false, "Escape"});
    out.push_back({FieldMagicKind::Purify, kAbilityPurify, kPurifyDefaultApCost, 0, false, false, true, "Purify"});
    out.push_back({FieldMagicKind::Revive, kAbilityRaiseDead, kReviveDefaultApCost, 0, false, false, false, "Revive"});
    return out;
}

FieldMagicRequest CampMenu::CastFieldMagic(FieldMagicKind kind, u32 ap_cost, i64 heal_power, CharacterId caster,
                                           CharacterId target, CampMenuBindings& bindings, bool party_wide,
                                           bool full_heal, bool cures_status, u32 ability_id) {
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
    req.ability_id = ability_id;
    req.party_wide = party_wide;

    if (kind == FieldMagicKind::Cure) {
        if (party_wide) {
            i64 total_healed = 0;
            for (const CharacterId member : bindings.roster->active_members) {
                total_healed += ApplyFieldCure(*bindings.roster, member, heal_power, full_heal, cures_status);
            }
            req.amount_healed = total_healed;
            m_status = std::format("Restored {} total HP to party.", req.amount_healed);
        } else {
            req.amount_healed = ApplyFieldCure(*bindings.roster, req.target, heal_power, full_heal, cures_status);
            m_status = std::format("Restored {} HP.", req.amount_healed);
        }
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
        req.target_area = kDefaultWorldAreaId;
        req.to_world_map = true;
        m_status = "Warping to destination.";
    } else if (kind == FieldMagicKind::Escape) {
        req.target_area = kDefaultWorldAreaId;
        req.to_world_map = true;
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

    if (!ConsumeOneSkillInk(inventory, free_skill_notes)) return false;
    if (donor_ch->progression.HasEnemySkill(skill_id)) {
        return recipient_ch->progression.AddEnemySkill(skill_id);
    }
    return recipient_ch->progression.AddAbility(skill_id);
}

bool CampMenu::DepositSkillNote(party::PartyRoster& roster, party::Inventory& inventory, SkillNoteBook& notes,
                                CharacterId donor, u32 skill_id, bool free_skill_notes) {
    if (!donor.Valid() || skill_id == 0u || notes.HasSkill(skill_id)) return false;
    auto* donor_ch = roster.Find(donor);
    if (donor_ch == nullptr || !donor_ch->progression.HasAnySkill(skill_id)) return false;
    if (!ConsumeOneSkillInk(inventory, free_skill_notes)) return false;
    const bool is_enemy = donor_ch->progression.HasEnemySkill(skill_id);
    const bool removed =
        is_enemy ? donor_ch->progression.RemoveEnemySkill(skill_id) : donor_ch->progression.RemoveAbility(skill_id);
    if (!removed) return false;
    return notes.AddSkill(skill_id);
}

bool CampMenu::WithdrawSkillNote(party::PartyRoster& roster, SkillNoteBook& notes, CharacterId recipient,
                                 u32 skill_id) {
    if (!recipient.Valid() || skill_id == 0u || !notes.HasSkill(skill_id)) return false;
    auto* recipient_ch = roster.Find(recipient);
    if (recipient_ch == nullptr || recipient_ch->progression.HasAnySkill(skill_id)) return false;
    if (!recipient_ch->progression.AddEnemySkill(skill_id)) return false;
    return notes.RemoveSkill(skill_id);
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

CampMenuResult CampMenu::TickWarpPicker(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    const Span<const WarpDestination> dests =
        bindings.warp_destinations.empty() ? DefaultWarpDestinations() : bindings.warp_destinations;
    if (dests.empty()) {
        m_warp_picker_open = false;
        return CampMenuResult::Active;
    }
    const usize count = dests.size();
    if (m_warp_picker_row >= count) m_warp_picker_row = count - 1u;
    if ((repeated & sdk::kInputUp) != 0u) m_warp_picker_row = (m_warp_picker_row + count - 1u) % count;
    if ((repeated & sdk::kInputDown) != 0u) m_warp_picker_row = (m_warp_picker_row + 1u) % count;
    if ((pressed & sdk::kInputConfirm) != 0u) {
        const CharacterId caster = ActiveMember(bindings);
        const auto& dest = dests[m_warp_picker_row];
        FieldMagicRequest r = CastFieldMagic(FieldMagicKind::Warp, m_pending_warp_ap_cost, 0, caster, caster, bindings,
                                             false, false, false, m_pending_warp_ability_id);
        if (r.kind == FieldMagicKind::Warp) {
            r.target_area = dest.area_id;
            r.target_pos = dest.spawn_pos;
            r.to_world_map = dest.to_world_map;
            m_last_magic = r;
            m_status = std::format("Warping to {}.", dest.name);
            m_warp_picker_open = false;
            m_open = false;
            return CampMenuResult::WarpRequested;
        }
        m_warp_picker_open = false;
    }
    return CampMenuResult::Active;
}

CampMenuResult CampMenu::TickMagic(u32 repeated, u32 pressed, CampMenuBindings& bindings) {
    if (m_warp_picker_open) {
        return TickWarpPicker(repeated, pressed, bindings);
    }
    if ((pressed & (sdk::kInputLeft | sdk::kInputRight)) != 0u && bindings.roster != nullptr &&
        bindings.roster->active_members.size() >= 2u) {
        const usize n = bindings.roster->active_members.size();
        const usize delta = (pressed & sdk::kInputLeft) != 0u ? (n - 1u) : 1u;
        m_member_index = (m_member_index + delta) % n;
        m_row = 0u;
        m_last_sfx = CampMenuSfx::Cursor;
        return CampMenuResult::Active;
    }

    const CharacterId caster = ActiveMember(bindings);
    const auto spells = CollectKnownFieldSpells(bindings, caster);
    if (spells.empty()) {
        m_row = 0u;
        if ((pressed & sdk::kInputConfirm) != 0u) m_status = "No field spells learned.";
        return CampMenuResult::Active;
    }

    const usize count = spells.size();
    if (m_row >= count) m_row = count - 1u;
    if ((repeated & sdk::kInputUp) != 0u) m_row = (m_row + count - 1u) % count;
    if ((repeated & sdk::kInputDown) != 0u) m_row = (m_row + 1u) % count;
    if ((pressed & sdk::kInputConfirm) == 0u) return CampMenuResult::Active;

    const FieldMagicSpell& spell = spells[m_row];
    if (spell.kind == FieldMagicKind::Cure) {
        const CharacterId target = PickFieldHealTarget(bindings, caster, false);
        (void)CastFieldMagic(FieldMagicKind::Cure, spell.ap_cost, spell.heal_power, caster, target, bindings,
                             spell.party_wide, spell.full_heal, spell.cures_status, spell.ability_id);
    } else if (spell.kind == FieldMagicKind::Warp) {
        if (bindings.use_warp_picker || !bindings.warp_destinations.empty()) {
            if (bindings.roster != nullptr) {
                const auto* ch = bindings.roster->Find(caster);
                if (ch != nullptr && std::cmp_less(ch->vitals.ap, spell.ap_cost)) {
                    m_status = "Not enough AP.";
                    return CampMenuResult::Active;
                }
            }
            m_warp_picker_open = true;
            m_warp_picker_row = 0u;
            m_pending_warp_ap_cost = spell.ap_cost;
            m_pending_warp_ability_id = spell.ability_id;
            m_status = "Select Warp destination.";
            return CampMenuResult::Active;
        }
        const FieldMagicRequest r = CastFieldMagic(FieldMagicKind::Warp, spell.ap_cost, 0, caster, caster, bindings,
                                                   false, false, false, spell.ability_id);
        if (r.kind == FieldMagicKind::Warp) {
            m_open = false;
            return CampMenuResult::WarpRequested;
        }
    } else if (spell.kind == FieldMagicKind::Escape) {
        const FieldMagicRequest r = CastFieldMagic(FieldMagicKind::Escape, spell.ap_cost, 0, caster, caster, bindings,
                                                   false, false, false, spell.ability_id);
        if (r.kind == FieldMagicKind::Escape) {
            m_open = false;
            return CampMenuResult::EscapeRequested;
        }
    } else if (spell.kind == FieldMagicKind::Purify) {
        const CharacterId target = PickFieldStatusTarget(bindings, caster);
        (void)CastFieldMagic(FieldMagicKind::Purify, spell.ap_cost, 0, caster, target, bindings, false, false, true,
                             spell.ability_id);
    } else if (spell.kind == FieldMagicKind::Revive) {
        const CharacterId target = PickFieldHealTarget(bindings, caster, true);
        (void)CastFieldMagic(FieldMagicKind::Revive, spell.ap_cost, 0, caster, target, bindings, false, false, false,
                             spell.ability_id);
    }
    return CampMenuResult::Active;
}

} // namespace bof3::menu
