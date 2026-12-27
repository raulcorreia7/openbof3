#include <bof3/extras/scene/dev_room_actions.hpp>
#include <bof3/systems/core/components.hpp>
#include <bof3/systems/party/equipment.hpp>
#include <bof3/systems/party/growth_table.hpp>
#include <bof3/systems/party/progression.hpp>
#include <bof3/systems/party/stats.hpp>
#include <bof3/systems/party/vitals.hpp>

#include <algorithm>
#include <array>
#include <cstring>

namespace bof3::extras {
namespace {

using ::core::f64;
using ::core::i32;
using ::core::i64;
using ::core::Span;
using ::core::Str;
using ::core::StrView;
using ::core::u32;
using ::core::u8;
using ::core::usize;

constexpr u32 kGeneFlagBase = 1024u;
constexpr u32 kTotalDragonGenes = 18u;
constexpr i64 kDevRoomZennyGrant = 50000;

constexpr std::array<i64, 7u> kDevRoomLevelTiers{1, 15, 35, 60, 99, 250, 1000};
constexpr std::array<sim::scaling::ScaleCurve, 5u> kDevRoomCurves{
    sim::scaling::ScaleCurve::Balanced,  sim::scaling::ScaleCurve::Dynamic, sim::scaling::ScaleCurve::Challenge,
    sim::scaling::ScaleCurve::Overdrive, sim::scaling::ScaleCurve::Off,
};
constexpr std::array<i32, 5u> kDevRoomDragonTiers{0, 5, 10, 15, 20};

constexpr i32 kBossPartBaseHp = 600;
constexpr i32 kBossPartHpStep = 180;
constexpr u32 kBossPartBaseAp = 120u;
constexpr u32 kBossPartApStep = 8u;
constexpr i32 kBossPartBasePwr = 28;
constexpr i32 kBossPartBaseDef = 18;
constexpr i32 kBossPartBaseAgl = 16;
constexpr u32 kBossPartBaseInt = 20u;
constexpr u32 kBossPartMinLvl = 5u;
constexpr i32 kBossPartBaseXp = 100;
constexpr i32 kBossPartXpStep = 25;
constexpr i32 kBossPartBaseMoney = 80;
constexpr i32 kBossPartMoneyStep = 20;
constexpr ::core::u16 kRipperPackEncounterId = 203u;
constexpr usize kRipperPackCount = 3u;
constexpr i32 kSuperBossHp = 2500;
constexpr i32 kDrillHp = 120;
constexpr u32 kSuperBossAp = 240u;
constexpr u32 kDrillAp = 24u;
constexpr i32 kSuperBossPwr = 65;
constexpr i32 kDrillPwr = 18;
constexpr i32 kSuperBossDef = 42;
constexpr i32 kDrillDef = 12;
constexpr i32 kSuperBossAgl = 34;
constexpr i32 kDrillAgl = 14;
constexpr u32 kSuperBossInt = 48u;
constexpr u32 kDrillInt = 12u;
constexpr u32 kSuperBossLvl = 40u;
constexpr u32 kDrillLvl = 10u;
constexpr i32 kSuperBossXp = 1200;
constexpr i32 kDrillXp = 45;
constexpr i32 kSuperBossMoney = 800;
constexpr i32 kDrillMoney = 30;

[[nodiscard]] StrView CurveDisplayName(sim::scaling::ScaleCurve curve) noexcept {
    switch (curve) {
    case sim::scaling::ScaleCurve::Off:
        return "Classic";
    case sim::scaling::ScaleCurve::Balanced:
        return "Balanced";
    case sim::scaling::ScaleCurve::Dynamic:
        return "Dynamic";
    case sim::scaling::ScaleCurve::Challenge:
        return "Challenge";
    case sim::scaling::ScaleCurve::Overdrive:
        return "Overdrive";
    }
    return "Balanced";
}

} // namespace

void RecruitAllDevRoomHeroes(DevRoomActionContext& ctx) {
    if (ctx.registry == nullptr || ctx.roster == nullptr || ctx.catalog == nullptr) return;
    struct HeroSeed {
        u32 id;
        StrView name;
        StrView slug;
    };
    constexpr std::array<HeroSeed, 7u> kHeroes{{
        {0u, "Ryu", "ryu"},
        {1u, "Nina", "nina"},
        {2u, "Rei", "rei"},
        {3u, "Teepo", "teepo"},
        {4u, "Momo", "momo"},
        {5u, "Peco", "peco"},
        {6u, "Garr", "garr"},
    }};
    auto& reg = *ctx.registry;
    auto& roster = *ctx.roster;
    for (const auto& h : kHeroes) {
        bool exists = false;
        for (const sim::Entity e : roster.active_members) {
            if (const auto* id = reg.try_get<CharacterIdentity>(e); id != nullptr && id->character_id == h.id) {
                exists = true;
            }
        }
        for (const sim::Entity e : roster.reserve_members) {
            if (const auto* id = reg.try_get<CharacterIdentity>(e); id != nullptr && id->character_id == h.id) {
                exists = true;
            }
        }
        if (exists) continue;
        const sim::Entity e = reg.create();
        CharacterIdentity ident{};
        ident.character_id = h.id;
        ident.joined = true;
        ident.name.fill('\0');
        const usize n = std::min<usize>(h.name.size(), CharacterIdentity::kNameCapacity - 1u);
        std::memcpy(ident.name.data(), h.name.data(), n);
        reg.emplace<CharacterIdentity>(e, ident);
        reg.emplace<Combatant>(e, Combatant{.slot = static_cast<u32>(roster.ActiveCount()), .is_ally = true});
        constexpr i64 kSeedLevel = 15;
        constexpr i64 kSeedMinHp = 120;
        constexpr i64 kSeedMinAp = 30;
        constexpr i64 kSeedMinPwr = 24;
        constexpr i64 kSeedMinDef = 18;
        constexpr i64 kSeedMinAgl = 20;
        constexpr i64 kSeedMinInt = 18;
        constexpr f64 kFullAccuracy = 100.0;
        const auto step = party::GrowthService::QueryStep(*ctx.catalog, h.slug, kSeedLevel);
        party::BaseAttributes base{};
        base.max_hp = std::max<i64>(kSeedMinHp, step.hp);
        base.max_ap = std::max<i64>(kSeedMinAp, step.ap);
        base.power = std::max<i64>(kSeedMinPwr, step.power);
        base.defense = std::max<i64>(kSeedMinDef, step.defense);
        base.agility = std::max<i64>(kSeedMinAgl, step.agility);
        base.intelligence = std::max<i64>(kSeedMinInt, step.intelligence);
        base.level = kSeedLevel;
        reg.emplace<party::BaseAttributes>(e, base);
        party::ResolvedAttributes res{};
        res.max_hp = base.max_hp;
        res.max_ap = base.max_ap;
        res.power = base.power;
        res.defense = base.defense;
        res.agility = base.agility;
        res.intelligence = base.intelligence;
        res.level = base.level;
        res.accuracy = kFullAccuracy;
        reg.emplace<party::ResolvedAttributes>(e, res);
        reg.emplace<party::Vitals>(e, party::Vitals{.hp = res.max_hp, .ap = res.max_ap});
        reg.emplace<party::CharacterProgression>(e);
        reg.emplace<party::EquipmentLoadout>(e);
        (void)party::AddPartyMember(roster, e, true);
    }
}

void HealPartyFull(sim::EntityStore& reg, const party::PartyRoster& roster) noexcept {
    auto heal_list = [&](Span<const sim::Entity> list) {
        for (const sim::Entity e : list) {
            if (!reg.valid(e)) continue;
            if (auto* v = reg.try_get<party::Vitals>(e)) {
                if (const auto* r = reg.try_get<party::ResolvedAttributes>(e)) {
                    v->hp = std::max<i64>(1, r->max_hp);
                    v->ap = std::max<i64>(0, r->max_ap);
                }
            }
            if (auto* st = reg.try_get<StatusAilments>(e)) *st = {};
        }
    };
    heal_list(roster.active_members);
    heal_list(roster.reserve_members);
}

void ApplyDevRoomPartyLevel(sim::EntityStore& reg, const party::PartyRoster& roster, i64 target_level) {
    auto scale_member = [&](sim::Entity e) {
        if (!reg.valid(e)) return;
        constexpr i64 kBaseHp = 40;
        constexpr i64 kHpPerLvl = 22;
        constexpr i64 kBaseAp = 12;
        constexpr i64 kApPerLvl = 6;
        constexpr i64 kBaseStat = 10;
        constexpr i64 kStatPerLvl = 4;
        const i64 hp = kBaseHp + target_level * kHpPerLvl;
        const i64 ap = kBaseAp + target_level * kApPerLvl;
        const i64 stat = kBaseStat + target_level * kStatPerLvl;
        if (auto* b = reg.try_get<party::BaseAttributes>(e)) {
            b->level = target_level;
            b->max_hp = hp;
            b->max_ap = ap;
            b->power = stat;
            b->defense = stat;
            b->agility = stat;
            b->intelligence = stat;
        }
        if (auto* r = reg.try_get<party::ResolvedAttributes>(e)) {
            r->level = target_level;
            r->max_hp = hp;
            r->max_ap = ap;
            r->power = stat;
            r->defense = stat;
            r->agility = stat;
            r->intelligence = stat;
        }
        if (auto* v = reg.try_get<party::Vitals>(e)) {
            v->hp = hp;
            v->ap = ap;
        }
    };
    for (const sim::Entity e : roster.active_members) scale_member(e);
    for (const sim::Entity e : roster.reserve_members) scale_member(e);
}

i64 AdvanceDevRoomLevelTier(DevRoomActionContext& ctx) {
    if (ctx.level_tier == nullptr || ctx.registry == nullptr || ctx.roster == nullptr) return 1;
    *ctx.level_tier = static_cast<u8>((*ctx.level_tier + 1u) % kDevRoomLevelTiers.size());
    const i64 lvl = kDevRoomLevelTiers[*ctx.level_tier];
    ApplyDevRoomPartyLevel(*ctx.registry, *ctx.roster, lvl);
    if (ctx.inventory != nullptr) {
        ctx.inventory->currency = std::max<i64>(ctx.inventory->currency, kDevRoomZennyGrant);
    }
    return lvl;
}

StrView AdvanceDevRoomScalingTier(DevRoomActionContext& ctx, i32& out_dragon_tier) noexcept {
    if (ctx.scaling_tier == nullptr || ctx.scaling == nullptr) {
        out_dragon_tier = 0;
        return "Classic";
    }
    *ctx.scaling_tier = static_cast<u8>((*ctx.scaling_tier + 1u) % kDevRoomCurves.size());
    ctx.scaling->active_curve = kDevRoomCurves[*ctx.scaling_tier];
    ctx.scaling->dragon_tier = kDevRoomDragonTiers[*ctx.scaling_tier];
    out_dragon_tier = ctx.scaling->dragon_tier;
    return CurveDisplayName(ctx.scaling->active_curve);
}

void UnlockAllDevRoomDragonGenes(bof3::core::FlagBank& flags) noexcept {
    for (u32 g = 0u; g < kTotalDragonGenes; ++g) flags.Set(kGeneFlagBase + g);
}

std::vector<Enemy> BuildDevRoomEncounterFoes(const story::ProgramRegistry<story::boss::BossOverlayProgram>& bosses,
                                             const DevRoomEntitySpec& spec) {
    std::vector<Enemy> foes{};
    const bool is_boss = (spec.role == DevRoomEntityRole::BossFight);
    const i32 enc_i32 = static_cast<i32>(spec.encounter_id);
    if (is_boss) {
        if (const auto* prog = bosses.Find(spec.encounter_id); prog != nullptr && prog->part_count > 0u) {
            for (u8 i = 0u; i < prog->part_count; ++i) {
                Enemy foe{};
                foe.id = std::max<u32>(1u, spec.encounter_id);
                foe.special_id = spec.encounter_id;
                foe.name = prog->parts[i].name.empty() ? Str{spec.name} : Str{prog->parts[i].name};
                foe.hp = kBossPartBaseHp + enc_i32 * kBossPartHpStep;
                foe.ap = kBossPartBaseAp + u32{spec.encounter_id} * kBossPartApStep;
                foe.pwr = kBossPartBasePwr + enc_i32 * 2;
                foe.def = kBossPartBaseDef + enc_i32;
                foe.agl = kBossPartBaseAgl + enc_i32;
                foe.intellect = kBossPartBaseInt + u32{spec.encounter_id};
                foe.level = std::max<u32>(kBossPartMinLvl, spec.encounter_id);
                foe.xp = kBossPartBaseXp + enc_i32 * kBossPartXpStep;
                foe.money = kBossPartBaseMoney + enc_i32 * kBossPartMoneyStep;
                foes.push_back(std::move(foe));
            }
            return foes;
        }
    }
    const usize count = (spec.encounter_id == kRipperPackEncounterId) ? kRipperPackCount : 1u;
    for (usize i = 0u; i < count; ++i) {
        Enemy foe{};
        foe.id = std::max<u32>(1u, spec.encounter_id);
        foe.special_id = is_boss ? spec.encounter_id : 0u;
        foe.name = Str{spec.name};
        foe.hp = is_boss ? kSuperBossHp : kDrillHp;
        foe.ap = is_boss ? kSuperBossAp : kDrillAp;
        foe.pwr = is_boss ? kSuperBossPwr : kDrillPwr;
        foe.def = is_boss ? kSuperBossDef : kDrillDef;
        foe.agl = is_boss ? kSuperBossAgl : kDrillAgl;
        foe.intellect = is_boss ? kSuperBossInt : kDrillInt;
        foe.level = is_boss ? kSuperBossLvl : kDrillLvl;
        foe.xp = is_boss ? kSuperBossXp : kDrillXp;
        foe.money = is_boss ? kSuperBossMoney : kDrillMoney;
        foes.push_back(std::move(foe));
    }
    return foes;
}

} // namespace bof3::extras
