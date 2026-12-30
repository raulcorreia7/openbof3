#include "dev_room_actions.hpp"

#include <bof3/extras/dev_room.hpp>
#include <bof3/extras/enhanced_settings.hpp>
#include <bof3/extras/scaling_runtime.hpp>
#include <bof3/render/audio/spu_synth.hpp>
#include <bof3/story/encounters/bosses.hpp>
#include <bof3/story/registry.hpp>
#include <bof3/systems/battle/combat_resolver.hpp>
#include <bof3/systems/core/catalog_view.hpp>
#include <bof3/systems/core/flag_bank.hpp>
#include <bof3/systems/party/growth_table.hpp>
#include <bof3/systems/party/inventory.hpp>
#include <bof3/systems/party/party.hpp>
#include <bof3/systems/party/stats.hpp>
#include <engine/core/achievements.hpp>

#include "host_internal.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>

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
constexpr usize kDevRoomLevelTierCount = 7u;
constexpr usize kDevRoomCurveCount = 5u;
constexpr usize kDevRoomHeroCount = 7u;

constexpr std::array<i64, kDevRoomLevelTierCount> kDevRoomLevelTiers{1, 15, 35, 60, 99, 250, 1000};
constexpr std::array<sim::scaling::ScaleCurve, kDevRoomCurveCount> kDevRoomCurves{
    sim::scaling::ScaleCurve::Balanced,  sim::scaling::ScaleCurve::Dynamic, sim::scaling::ScaleCurve::Challenge,
    sim::scaling::ScaleCurve::Overdrive, sim::scaling::ScaleCurve::Off,
};
constexpr std::array<i32, kDevRoomCurveCount> kDevRoomDragonTiers{0, 5, 10, 15, 20};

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

[[nodiscard]] bool RosterHasHeroId(const party::PartyRoster& roster, u32 char_id) noexcept {
    const auto has_in = [&](Span<const CharacterId> list) noexcept {
        return std::ranges::any_of(list, [&](CharacterId id) noexcept {
            const auto* ch = roster.Find(id);
            return ch != nullptr && ch->identity.character_id == char_id;
        });
    };
    return has_in(roster.active_members) || has_in(roster.reserve_members);
}

void GrantAuthenticHeroAbilities(party::Character& ch) {
    const auto learn = [&](std::initializer_list<u32> ids) {
        for (const u32 ab : ids) (void)ch.progression.AddAbility(ab);
    };
    switch (ch.identity.character_id) {
    case 0u: // Ryu: Accession + Heal, Protect, Rejuvenate, Vitalize, Purify
        learn({battle::kAbilityAccession, 70u, 82u, 71u, 73u, 75u});
        break;
    case 1u: // Nina: Frost, Cyclone, Jolt, Simoon, Weaken, Blunt
        learn({94u, 100u, 97u, 103u, 90u, 89u});
        break;
    case 2u: // Rei: Weretiger, Pilfer, Jolt, Speed, Silence
        learn({64u, 65u, 97u, 84u, 87u});
        break;
    case 3u: // Teepo: Flare, Fireblast, Heal, Silence, Blunt
        learn({91u, 92u, 70u, 87u, 89u});
        break;
    case 4u: // Momo: Heal, Might, Protect, Speed, Flare
        learn({70u, 85u, 82u, 84u, 91u});
        break;
    case 5u: // Peco: FireBreath, Rest, Frost, Protect
        learn({46u, 117u, 94u, 82u});
        break;
    case 6u: // Garr: Pyrokinesis, Kyrie, Fireblast, Flare
        learn({155u, 105u, 92u, 91u});
        break;
    default:
        break;
    }
}

void SeedExistingRosterAbilities(party::PartyRoster& roster) {
    for (const CharacterId id : roster.active_members) {
        if (auto* ch = roster.Find(id)) GrantAuthenticHeroAbilities(*ch);
    }
    for (const CharacterId id : roster.reserve_members) {
        if (auto* ch = roster.Find(id)) GrantAuthenticHeroAbilities(*ch);
    }
}

[[nodiscard]] LabLampBank& LampBankState() noexcept {
    static LabLampBank bank = LabLampBank::Mixed;
    return bank;
}

} // namespace

::core::Vec3 DevRoomChamberSpawn(DevRoomChamber chamber) noexcept {
    constexpr ::core::Vec3 kNorthWingSpawn{24.0f, 0.0f, 12.0f};
    constexpr ::core::Vec3 kEastWingSpawn{34.0f, 0.0f, 20.0f};
    constexpr ::core::Vec3 kWestWingSpawn{15.0f, 0.0f, 20.0f};
    constexpr ::core::Vec3 kSouthWingSpawn{24.0f, 0.0f, 29.0f};
    switch (chamber) {
    case DevRoomChamber::CentralHub:
        return kDevRoomHubSpawn;
    case DevRoomChamber::NorthAct1Bosses:
        return kNorthWingSpawn;
    case DevRoomChamber::EastMidGameBosses:
        return kEastWingSpawn;
    case DevRoomChamber::WestEndgameBosses:
        return kWestWingSpawn;
    case DevRoomChamber::SouthEnemyArena:
        return kSouthWingSpawn;
    }
    return kDevRoomHubSpawn;
}

LabLampBank ActiveDevRoomLampBank() noexcept {
    return LampBankState();
}

LabLampBank CycleActiveDevRoomLampBank() noexcept {
    auto& bank = LampBankState();
    bank = CycleLabLampBank(bank);
    return bank;
}

void RecruitAllDevRoomHeroes(DevRoomActionContext& ctx) {
    if (ctx.roster == nullptr || ctx.catalog == nullptr) return;
    struct HeroSeed {
        u32 id;
        StrView name;
        StrView slug;
    };
    constexpr std::array<HeroSeed, kDevRoomHeroCount> kHeroes{{
        {0u, "Ryu", "ryu"},
        {1u, "Nina", "nina"},
        {2u, "Rei", "rei"},
        {3u, "Teepo", "teepo"},
        {4u, "Momo", "momo"},
        {5u, "Peco", "peco"},
        {6u, "Garr", "garr"},
    }};
    auto& roster = *ctx.roster;
    constexpr i64 kSeedLevel = 15;
    constexpr i64 kSeedMinHp = 120;
    constexpr i64 kSeedMinAp = 30;
    constexpr i64 kSeedMinPwr = 24;
    constexpr i64 kSeedMinDef = 18;
    constexpr i64 kSeedMinAgl = 20;
    constexpr i64 kSeedMinInt = 18;
    constexpr f64 kFullAccuracy = 100.0;

    for (const auto& h : kHeroes) {
        if (RosterHasHeroId(roster, h.id)) continue;
        party::Character ch{};
        ch.identity.character_id = h.id;
        ch.identity.joined = true;
        ch.identity.name.fill('\0');
        const usize n = std::min<usize>(h.name.size(), CharacterIdentity::kNameCapacity - 1u);
        std::memcpy(ch.identity.name.data(), h.name.data(), n);
        ch.combatant.slot = static_cast<u32>(roster.ActiveCount());
        ch.combatant.is_ally = true;

        const auto step = party::GrowthService::QueryStep(*ctx.catalog, h.slug, kSeedLevel);
        ch.base.max_hp = std::max<i64>(kSeedMinHp, step.hp);
        ch.base.max_ap = std::max<i64>(kSeedMinAp, step.ap);
        ch.base.power = std::max<i64>(kSeedMinPwr, step.power);
        ch.base.defense = std::max<i64>(kSeedMinDef, step.defense);
        ch.base.agility = std::max<i64>(kSeedMinAgl, step.agility);
        ch.base.intelligence = std::max<i64>(kSeedMinInt, step.intelligence);
        ch.base.level = kSeedLevel;
        ch.base.accuracy = kFullAccuracy;

        ch.stats.max_hp = ch.base.max_hp;
        ch.stats.max_ap = ch.base.max_ap;
        ch.stats.power = ch.base.power;
        ch.stats.defense = ch.base.defense;
        ch.stats.agility = ch.base.agility;
        ch.stats.intelligence = ch.base.intelligence;
        ch.stats.level = ch.base.level;
        ch.stats.accuracy = kFullAccuracy;
        ch.vitals = party::Vitals{.hp = ch.stats.max_hp, .ap = ch.stats.max_ap};
        ch.progression.level = kSeedLevel;
        ch.condition.joined = true;
        ch.dirty_stats = false;
        GrantAuthenticHeroAbilities(ch);

        const CharacterId cid = roster.CreateCharacter(std::move(ch));
        (void)roster.AddMember(cid, true);
    }
    SeedExistingRosterAbilities(roster);
}

void HealPartyFull(party::PartyRoster& roster) noexcept {
    const auto heal_list = [&](Span<const CharacterId> list) noexcept {
        for (const CharacterId id : list) {
            auto* ch = roster.Find(id);
            if (ch == nullptr) continue;
            ch->vitals.hp = std::max<i64>(1, ch->stats.max_hp);
            ch->vitals.ap = std::max<i64>(0, ch->stats.max_ap);
            ch->ailments = {};
            ch->condition.status_mask = party::kStatusNone;
        }
    };
    heal_list(roster.active_members);
    heal_list(roster.reserve_members);
}

void ApplyDevRoomPartyLevel(party::PartyRoster& roster, i64 target_level) {
    const auto scale_member = [&](CharacterId id) noexcept {
        auto* ch = roster.Find(id);
        if (ch == nullptr) return;
        constexpr i64 kBaseHp = 40;
        constexpr i64 kHpPerLvl = 22;
        constexpr i64 kBaseAp = 12;
        constexpr i64 kApPerLvl = 6;
        constexpr i64 kBaseStat = 10;
        constexpr i64 kStatPerLvl = 4;
        const i64 hp = kBaseHp + target_level * kHpPerLvl;
        const i64 ap = kBaseAp + target_level * kApPerLvl;
        const i64 stat = kBaseStat + target_level * kStatPerLvl;
        ch->base.level = target_level;
        ch->base.max_hp = hp;
        ch->base.max_ap = ap;
        ch->base.power = stat;
        ch->base.defense = stat;
        ch->base.agility = stat;
        ch->base.intelligence = stat;
        ch->stats.level = target_level;
        ch->stats.max_hp = hp;
        ch->stats.max_ap = ap;
        ch->stats.power = stat;
        ch->stats.defense = stat;
        ch->stats.agility = stat;
        ch->stats.intelligence = stat;
        ch->progression.level = target_level;
        ch->vitals.hp = hp;
        ch->vitals.ap = ap;
        ch->dirty_stats = false;
        GrantAuthenticHeroAbilities(*ch);
    };
    for (const CharacterId id : roster.active_members) scale_member(id);
    for (const CharacterId id : roster.reserve_members) scale_member(id);
}

i64 AdvanceDevRoomLevelTier(DevRoomActionContext& ctx) {
    if (ctx.level_tier == nullptr || ctx.roster == nullptr) return 1;
    *ctx.level_tier = static_cast<u8>((*ctx.level_tier + 1u) % kDevRoomLevelTiers.size());
    const i64 lvl = kDevRoomLevelTiers[*ctx.level_tier];
    ApplyDevRoomPartyLevel(*ctx.roster, lvl);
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

std::vector<Enemy> BuildDevRoomEncounterFoes(const story::ProgramRegistry<story::boss::BossEncounter>& bosses,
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

namespace bof3::scene {
namespace {

constexpr u32 kBlockingStepLimit = 4u;
constexpr usize kFullHeroRosterCount = 7u;
constexpr usize kClassicActivePartyCount = 3u;
constexpr u32 kClassicActivePartyLimit = 3u;
constexpr i64 kDevRoomZennyGrant = 50000;
constexpr u32 kDevRoomArmoryShopNpcId = 9501u;
constexpr u32 kDevRoomInnkeeperNpcId = 9502u;
constexpr u32 kDevRoomManilloNpcId = 9503u;
constexpr u32 kDevRoomClinicNpcId = 9504u;

sim::RenderImage MakeDevRoomShopNpcSprite(u32 primary_rgba, u32 accent_rgba) {
    constexpr u32 kW = 16u;
    constexpr u32 kH = 24u;
    sim::RenderImage img{};
    img.width = kW;
    img.height = kH;
    img.rgba.resize(usize{kW} * kH * 4u, ::core::byte{0});
    auto put = [&](u32 x, u32 y, u32 rgba) {
        const usize off = (usize{y} * kW + x) * 4u;
        img.rgba[off + 0u] = static_cast<::core::byte>((rgba >> 16u) & 0xFFu);
        img.rgba[off + 1u] = static_cast<::core::byte>((rgba >> 8u) & 0xFFu);
        img.rgba[off + 2u] = static_cast<::core::byte>(rgba & 0xFFu);
        img.rgba[off + 3u] = static_cast<::core::byte>((rgba >> 24u) & 0xFFu);
    };
    for (u32 y = 2u; y < kH - 2u; ++y) {
        for (u32 x = 3u; x < kW - 3u; ++x) {
            const bool accent = (y < 9u && x >= 5u && x < kW - 5u) || y == 9u || y == 10u || x == 3u || x == kW - 4u;
            put(x, y, accent ? accent_rgba : primary_rgba);
        }
    }
    return img;
}

void PopulateDevRoomArmoryAndShops(FieldMap& map, const GameContent* content) {
    struct ShopNpcDef {
        u32 id;
        Vec2 pos;
        StrView msg;
        u32 primary;
        u32 accent;
        usize sprite_hint;
    };
    constexpr std::array<ShopNpcDef, 4u> kNpcs{{
        {kDevRoomArmoryShopNpcId,
         {17.5f, 28.0f},
         "Welcome to the Dev Armory & Item Shop!",
         0xFFD4AC0Du,
         0xFF2C3E50u,
         4u},
        {kDevRoomInnkeeperNpcId,
         {22.5f, 28.0f},
         "Rest at the Sanctuary Inn and save your journey?",
         0xFF2ECC71u,
         0xFFF9E79Fu,
         5u},
        {kDevRoomManilloNpcId,
         {20.0f, 27.5f},
         "Manillo Trade Counter: trade fish or coins!",
         0xFF3498DBu,
         0xFFF4D03Fu,
         6u},
        {kDevRoomClinicNpcId,
         {24.5f, 28.0f},
         "Elemental Inoculation Clinic: boost resistances!",
         0xFFAF7AC5u,
         0xFFFDEDECu,
         7u},
    }};
    for (const auto& npc : kNpcs) {
        const bool exists = std::ranges::any_of(map.placements, [&](const Placement& p) { return p.id == npc.id; });
        if (exists) continue;
        const usize msg_idx = map.messages.size();
        map.messages.emplace_back(npc.msg);
        Placement p{};
        p.id = npc.id;
        p.kind = PlacementKind::Actor;
        p.position = npc.pos;
        p.blocks_walk = true;
        p.message_index = msg_idx;
        if (content != nullptr && !content->sprites.empty()) {
            const auto& spr = content->sprites[npc.sprite_hint % content->sprites.size()];
            if (spr.width > 0u && spr.height > 0u && (!spr.rgba.empty() || !spr.view.empty())) {
                p.image = spr;
            }
        }
        if (p.image.width == 0u || p.image.height == 0u) {
            p.image = MakeDevRoomShopNpcSprite(npc.primary, npc.accent);
        }
        map.placements.push_back(std::move(p));
    }
}

void OpenDevRoomDialogue(FieldScene& field, const Str& hero_name, StrView speaker, StrView text,
                         FieldDialogueAction action = FieldDialogueAction::None, Span<const StrView> choices = {}) {
    dialogue::RetailMessageRequest req{};
    req.area_index = field.area_id;
    req.speaker = speaker;
    req.portrait_id = -1;
    req.raw_text = text;
    req.choices.assign(choices.begin(), choices.end());
    field.dialogue_box.Open(req, {.hero_name = hero_name});
    field.pending_dialogue_action = action;
}

StrView ToggleDevRoomPartyKeeper(SceneHost& host, extras::DevRoomActionContext& ctx) {
    auto& roster = host.Roster();
    const usize before_total = roster.active_members.size() + roster.reserve_members.size();
    const usize before_active = roster.active_members.size();
    extras::RecruitAllDevRoomHeroes(ctx);
    if (before_total >= kFullHeroRosterCount && before_active > kClassicActivePartyCount) {
        host.SetPartyLimit(kClassicActivePartyLimit);
    } else {
        host.EnhancedSettings().party_limit = 0u;
        while (!roster.reserve_members.empty()) {
            roster.active_members.push_back(roster.reserve_members.front());
            roster.reserve_members.erase(roster.reserve_members.begin());
        }
        extras::OnPartyStateAchievements(host.Achievements(), roster.active_members.size(), 1, host.TickCount());
    }
    extras::HealPartyFull(roster);
    return roster.active_members.size() > kClassicActivePartyCount ? StrView{"All 7 heroes active and healed!"}
                                                                   : StrView{"Classic 3-hero party active and healed!"};
}

} // namespace

bool SceneHost::IsBlockingStoryArea(u16 area_id) const noexcept {
    if (area_id == kDaunaMineAreaId && m_active_scenario_id == story::Id(story::Chapter::DaunaMine) &&
        m_scene_step < kBlockingStepLimit) {
        return true;
    }
    if (m_active_scenario_id == story::Id(story::Chapter::MyriaStation) && m_scene_step < kBlockingStepLimit) {
        return true;
    }
    return false;
}

DevRoomEntryVerdict SceneHost::CanEnterDevRoom() const noexcept {
    if (m_ending_credits_active || m_fade.active || m_video_stream != 0u) {
        return DevRoomEntryVerdict::BlockedActiveCutscene;
    }
    if (const auto* field = std::get_if<FieldScene>(&m_scene)) {
        if (IsDevRoomArea(field->area_id)) return DevRoomEntryVerdict::BlockedAlreadyInside;
        if (field->dialogue_box.Active()) return DevRoomEntryVerdict::BlockedActiveCutscene;
        for (const auto& st : field->npc_states) {
            if (st.script_state.script_active && !st.script_state.ended) {
                return DevRoomEntryVerdict::BlockedActiveCutscene;
            }
        }
        return IsBlockingStoryArea(field->area_id) ? DevRoomEntryVerdict::BlockedStoryLockArea
                                                   : DevRoomEntryVerdict::Allowed;
    }
    if (std::holds_alternative<MenuScene>(m_scene)) {
        if (!m_return_location.valid) return DevRoomEntryVerdict::BlockedNotInGameplay;
        if (IsDevRoomArea(m_return_location.area_id)) return DevRoomEntryVerdict::BlockedAlreadyInside;
        return IsBlockingStoryArea(m_return_location.area_id) ? DevRoomEntryVerdict::BlockedStoryLockArea
                                                              : DevRoomEntryVerdict::Allowed;
    }
    return DevRoomEntryVerdict::BlockedNotInGameplay;
}

DevRoomEntryVerdict SceneHost::TryEnterDevRoom() {
    const DevRoomEntryVerdict verdict = CanEnterDevRoom();
    if (verdict != DevRoomEntryVerdict::Allowed) return verdict;
    if (const auto* field = std::get_if<FieldScene>(&m_scene)) {
        m_dev_room_return = DevRoomReturnSnapshot{
            .valid = true,
            .area_id = field->area_id,
            .area_slug = field->area_slug,
            .position = field->controller.Leader().position,
            .facing = field->controller.Leader().facing,
        };
    } else if (m_return_location.valid) {
        m_dev_room_return = DevRoomReturnSnapshot{
            .valid = true,
            .area_id = m_return_location.area_id,
            .area_slug = m_return_location.area_slug,
            .position = m_return_location.position,
            .facing = m_return_location.facing,
        };
    }
    BuildDevRoomFieldMap(m_dev_room_map, m_content);
    PopulateDevRoomArmoryAndShops(m_dev_room_map, m_content);
    m_dev_room_studio_mix = SpuSynth()->MixQuality() == audio::AudioMixQuality::StudioFloat32;
    m_dev_room_ducking = SpuSynth()->SfxDuckingEnabled();
    PlaySfxCue(sfx::kConfirm);
    EnterField(kDevRoomAreaId, kDevRoomAreaSlug, kDevRoomHubSpawn);
    return DevRoomEntryVerdict::Allowed;
}

void SceneHost::ExitDevRoom() {
    const DevRoomReturnSnapshot ret = m_dev_room_return;
    if (ret.valid) SetStudioMix(m_dev_room_studio_mix, m_dev_room_ducking);
    m_dev_room_return.valid = false;
    PlaySfxCue(sfx::kCancel);
    if (ret.valid) {
        EnterField(ret.area_id, ret.area_slug, ret.position);
        if (auto* field = std::get_if<FieldScene>(&m_scene)) {
            field->controller.SetLeaderFacing(ret.facing);
        }
    } else {
        EnterField(kDaunaMineAreaId, "area024");
    }
}

bool SceneHost::HandleDevRoomInteract(FieldScene& field, const Placement& target) {
    if (target.id == kDevRoomArmoryShopNpcId) {
        if (m_content != nullptr) {
            PlaySfxCue(sfx::kConfirm);
            EnterShop(0u, *m_content, menu::ShopConfig{.offers_equip_on_buy = true});
        } else {
            OpenDevRoomDialogue(field, m_hero_name, "Armory Merchant", "No retail item catalog mounted.");
        }
        return true;
    }
    if (target.id == kDevRoomInnkeeperNpcId) {
        PlaySfxCue(sfx::kConfirm);
        EnterInn(
            menu::InnOffer{.base_cost = 100u, .per_member_cost = 0u, .charge_per_member = false, .offer_save = true});
        return true;
    }
    if (target.id == kDevRoomManilloNpcId) {
        if (m_content != nullptr) {
            PlaySfxCue(sfx::kConfirm);
            EnterShop(0u, *m_content, menu::ShopConfig{.manillo_barter = true, .manillo_spot_index = 0u});
        } else {
            OpenDevRoomDialogue(field, m_hero_name, "Manillo Trader", "No retail item catalog mounted.");
        }
        return true;
    }
    if (target.id == kDevRoomClinicNpcId) {
        if (m_content != nullptr) {
            PlaySfxCue(sfx::kConfirm);
            EnterShop(0u, *m_content, menu::ShopConfig{.inoculation_clinic = true});
        } else {
            OpenDevRoomDialogue(field, m_hero_name, "Inoculation Clinic", "No retail item catalog mounted.");
        }
        return true;
    }
    const DevRoomEntitySpec* spec = FindDevRoomEntity(target.id);
    if (spec == nullptr) return false;
    extras::DevRoomActionContext ctx{
        .roster = &m_roster,
        .inventory = &m_inventory,
        .flags = &m_flags,
        .catalog = &m_catalog_view,
        .bosses = &Bosses(),
        .enhanced = &m_enhanced,
        .scaling = &m_scaling_state,
        .achievements = &m_achievements,
        .tick_count = m_tick_count,
        .level_tier = &m_dev_room_level_tier,
        .scaling_tier = &m_dev_room_scaling_tier,
    };
    switch (spec->role) {
    case DevRoomEntityRole::ReturnKeeper: {
        constexpr std::array<StrView, 2u> kExitChoices{"Yes, return", "Stay in Dev Hall"};
        OpenDevRoomDialogue(field, m_hero_name, spec->name, spec->dialogue, FieldDialogueAction::DevRoomExitConfirm,
                            kExitChoices);
        return true;
    }
    case DevRoomEntityRole::PartyKeeper: {
        const StrView msg = ToggleDevRoomPartyKeeper(*this, ctx);
        SyncFieldPartyForms(field);
        PlaySfxCue(sfx::kSpell);
        OpenDevRoomDialogue(field, m_hero_name, spec->name, msg);
        return true;
    }
    case DevRoomEntityRole::LevelMentor: {
        const i64 lvl = extras::AdvanceDevRoomLevelTier(ctx);
        PlaySfxCue(sfx::kConfirm);
        OpenDevRoomDialogue(field, m_hero_name, spec->name,
                            std::format("Party set to Lv {} (+{} Zenny)!", lvl, kDevRoomZennyGrant));
        return true;
    }
    case DevRoomEntityRole::GeneArchivist:
        extras::UnlockAllDevRoomDragonGenes(m_flags);
        for (const CharacterId cid : m_roster.active_members) {
            if (auto* ch = m_roster.Find(cid); ch != nullptr && ch->identity.character_id == 0u) {
                (void)ch->progression.AddAbility(battle::kAbilityAccession);
                for (const auto& gene : Dragons().Genes()) {
                    const ::core::StrID slug_id{gene.slug};
                    if (!std::ranges::contains(ch->dragon_genes.unlocked_genes, slug_id)) {
                        ch->dragon_genes.unlocked_genes.push_back(slug_id);
                    }
                }
            }
        }
        PlaySfxCue(sfx::kChest);
        OpenDevRoomDialogue(field, m_hero_name, spec->name, spec->dialogue);
        return true;
    case DevRoomEntityRole::ScalingHerald: {
        i32 dt = 0;
        const StrView curve_name = extras::AdvanceDevRoomScalingTier(ctx, dt);
        PlaySfxCue(sfx::kConfirm);
        OpenDevRoomDialogue(field, m_hero_name, spec->name,
                            std::format("Trial updated: {} / Dragon Tier {}.", curve_name, dt));
        return true;
    }
    case DevRoomEntityRole::AudioMixer: {
        const bool studio = SpuSynth()->MixQuality() == audio::AudioMixQuality::Hardware16;
        SetStudioMix(studio, studio);
        PlaySfxCue(sfx::kConfirm);
        OpenDevRoomDialogue(field, m_hero_name, spec->name,
                            studio ? "Studio mix with sound effect ducking." : "Hardware mix with ducking off.");
        return true;
    }
    case DevRoomEntityRole::HealShrine:
        extras::HealPartyFull(m_roster);
        PlaySfxCue(sfx::kSpell);
        OpenDevRoomDialogue(field, m_hero_name, spec->name, spec->dialogue);
        return true;
    case DevRoomEntityRole::BossFight:
    case DevRoomEntityRole::EnemyFight: {
        const auto foes = extras::BuildDevRoomEncounterFoes(Bosses(), *spec);
        PlaySfxCue(sfx::kConfirm);
        EnterBattle(spec->encounter_id, foes, spec->role == DevRoomEntityRole::BossFight);
        return true;
    }
    }
    return false;
}

} // namespace bof3::scene
