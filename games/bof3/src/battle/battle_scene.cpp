#include "battle_scene.hpp"

#include <bof3/battle_damage.hpp>
#include <bof3/encounter_layout.hpp>
#include <bof3/systems/enemy_scaling.hpp>
#include <bof3/systems/world_tier.hpp>

#include "camera/orbit_camera.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bof3 {
namespace {

constexpr f32 kEnemyRankSpacingZ = 1.6f;
constexpr f32 kAllyOriginShiftX = -2.0f;
constexpr f32 kDefaultBattleDistance = 28.0f;
constexpr f32 kZoomBattleDistance = 19.2f;
constexpr f32 kWideBattleDistance = 36.0f;
constexpr f32 kDefaultBattlePitch = OrbitCamera::kRetailPitchRad;
constexpr f32 kAllySpriteHeight = 1.65f;
constexpr f32 kAllySpriteWidth = 1.15f;
constexpr f32 kEnemySpriteHeight = 1.85f;
constexpr f32 kEnemySpriteWidth = 1.65f;
constexpr f32 kFlashDecayRate = 4.0f;
constexpr f32 kHitFlashDuration = 0.25f;
constexpr f32 kAttackAnimDuration = 0.35f;
constexpr f32 kCameraShakeDecay = 1.8f;
constexpr f32 kCameraShakeFreq = 17.0f;
constexpr f32 kCameraShakeAmp = 0.25f;
constexpr f32 kCameraTargetOffsetX = 0.8f;
constexpr f32 kCameraTargetOffsetY = 0.8f;
constexpr f32 kCameraYawOffsetRad = 0.65f;
constexpr f32 kTerrainCornerAvgScale = 0.25f;
constexpr usize kTerrainCornerLastIndex = 3u;
constexpr f32 kFlashActiveThreshold = 0.01f;
constexpr u32 kSpriteLayerBattle = 2u;
constexpr f32 kFlashTintG = 0.85f;
constexpr f32 kFlashTintB = 0.85f;
constexpr f64 kMinEnemyHpScale = 0.1;
constexpr usize kHolyResistIndex = 5u;
constexpr u32 kEnemyEventReprisalBit = 1u << 1;
constexpr u32 kDefaultEnemyEventFlags = kEnemyEventFlagAll;
constexpr u32 kEnemySpiralProbes = 16u;
constexpr f64 kLayoutMinSeparationSq = 0.8;
constexpr f64 kQuarterTurnRad = static_cast<f64>(math::kPi) * 0.5;
constexpr u32 kFacingMask = 3u;

// Party battle sprite indices matching importer/src/party_sprites.cpp (kBattleBase = 27).
constexpr u32 kChildBattleBase = 27u;
constexpr u32 kSlotOffsetRyu = 0u;
constexpr u32 kSlotOffsetNina = 1u;
constexpr u32 kSlotOffsetRei = 2u;
constexpr u32 kSlotOffsetTeepo = 3u;
constexpr u32 kSlotOffsetMomo = 4u;
constexpr u32 kSlotOffsetPeco = 5u;
constexpr u32 kSlotOffsetGarr = 6u;
constexpr u32 kDragonBattleBase = 34u;
constexpr u32 kDragonAltPaletteBase = 55u;
constexpr u32 kDragonFormSpriteCount = 9u;
constexpr u32 kWhelpBattleSprite = 44u;
constexpr u32 kPajamaRyuBattleSprite = 50u;
constexpr u32 kAdultRyuBattleSprite = 51u;
constexpr u32 kAdultNinaBattleSprite = 52u;
constexpr u32 kKaiserBattleSprite = 53u;
constexpr u32 kWeretigerBattleSprite = 54u;
constexpr u32 kWeretigerFormId = 0x64u;
constexpr u32 kCharRyuYoung = 0u;
constexpr u32 kCharNinaYoung = 1u;
constexpr u32 kCharGarr = 2u;
constexpr u32 kCharTeepo = 3u;
constexpr u32 kCharRei = 4u;
constexpr u32 kCharMomo = 5u;
constexpr u32 kCharPeco = 6u;
constexpr u32 kCharRyuAdult = 7u;
constexpr u32 kCharNinaAdult = 8u;
constexpr u32 kCharRyuPajamas = 9u;
constexpr u32 kCharWhelp = 10u;
constexpr u32 kDragonGeneMenuSentinel = 0xFFFF'FF00u;
constexpr u32 kMinBossPhaseForSignature = 2u;
constexpr u32 kSpiralStepMod = 4u;
constexpr u32 kSpiralStepShift = 2u;

[[nodiscard]] openbof::Float3 ToEngineVec3(Vec3 v) noexcept {
    return {v.x, v.y, v.z};
}

[[nodiscard]] bool IsKaiserSplice(u32 form_id) noexcept {
    const auto splice = static_cast<DragonSpliceId>(form_id);
    return splice == DragonSpliceId::TrueKaiser || splice == DragonSpliceId::FailureKaiser ||
           splice == DragonSpliceId::BerserkKaiser;
}

[[nodiscard]] EncounterLayout::Point EnemySpiralOffset(u32 probe) noexcept {
    if (probe == 0u) return {0.0, 0.0};
    const f64 ring = static_cast<f64>((probe >> kSpiralStepShift) + 1u);
    switch (probe % kSpiralStepMod) {
    case 0u:
        return {ring, 0.0};
    case 1u:
        return {0.0, ring};
    case 2u:
        return {-ring, 0.0};
    default:
        return {0.0, -ring};
    }
}

[[nodiscard]] u32 YawToFacingQuadrant(f32 yaw_rad) noexcept {
    const auto raw = static_cast<i32>(std::llround(static_cast<f64>(yaw_rad) / kQuarterTurnRad));
    return static_cast<u32>(raw) & kFacingMask;
}

[[nodiscard]] bool PointsSeparated(EncounterLayout::Point a, EncounterLayout::Point b) noexcept {
    const f64 dx = a.x - b.x;
    const f64 dy = a.y - b.y;
    return (dx * dx + dy * dy) >= kLayoutMinSeparationSq;
}

[[nodiscard]] StrView GeneDisplayName(GeneId id) noexcept {
    constexpr auto kNames = std::to_array<StrView>({
        "Flame",
        "Frost",
        "Thunder",
        "Shadow",
        "Radiance",
        "Force",
        "Defender",
        "Eldritch",
        "Miracle",
        "Gross",
        "Thorn",
        "Reverse",
        "Mutant",
        "Unknown",
        "Trance",
        "Failure",
        "Fusion",
        "Infinity",
    });
    const auto idx = static_cast<usize>(id);
    return idx < kNames.size() ? kNames[idx] : StrView{"Gene"};
}

[[nodiscard]] i64 ScaleEnemyStat(i32 base_val, f64 mul, i64 min_val) noexcept {
    const f64 clamped = static_cast<f64>(std::max<i32>(static_cast<i32>(min_val), base_val));
    return std::max<i64>(min_val, static_cast<i64>(std::llround(clamped * mul)));
}

[[nodiscard]] f64 EnemyHpRatio(const entt::registry& reg, entt::entity e) noexcept {
    const auto* v = reg.try_get<systems::Vitals>(e);
    const auto* r = reg.try_get<systems::ResolvedAttributes>(e);
    if (v == nullptr || r == nullptr || r->max_hp <= 0) return 1.0;
    return std::clamp(static_cast<f64>(v->hp) / static_cast<f64>(r->max_hp), 0.0, 1.0);
}

[[nodiscard]] CommandChoice DecisionToCommand(const EnemyActionDecision& dec, Span<const entt::entity> allies) {
    CommandChoice choice{};
    if (dec.kind == EnemyChoiceKind::Defend) {
        choice.kind = ActionKind::Defend;
    } else if (dec.kind == EnemyChoiceKind::Escape) {
        choice.kind = ActionKind::Escape;
    } else if (dec.kind == EnemyChoiceKind::Ability && dec.skill_id != 0u) {
        choice.kind = ActionKind::Ability;
        choice.action_id = dec.skill_id;
    } else {
        choice.kind = ActionKind::Attack;
    }
    if (!allies.empty()) {
        const auto max_slot = static_cast<i32>(allies.size()) - 1;
        const i32 slot = std::clamp(dec.target_party_slot, 0, max_slot);
        choice.target = allies[static_cast<usize>(slot)];
    }
    return choice;
}

} // namespace

BattleScene::BattleScene() : m_growth(&m_masters), m_resolver(&m_spells, &m_dragons, &m_growth) {}

u32 BattleScene::PartyBattleAnimIndex(const CharacterIdentity* ident, u32 fallback_slot) noexcept {
    if (ident == nullptr) return kChildBattleBase + (fallback_slot % kDragonFormSpriteCount);
    switch (ident->character_id) {
    case kCharRyuYoung:
        return ident->age_stage > 0u ? kAdultRyuBattleSprite : (kChildBattleBase + kSlotOffsetRyu);
    case kCharNinaYoung:
        return ident->age_stage > 0u ? kAdultNinaBattleSprite : (kChildBattleBase + kSlotOffsetNina);
    case kCharGarr:
        return kChildBattleBase + kSlotOffsetGarr;
    case kCharTeepo:
        return kChildBattleBase + kSlotOffsetTeepo;
    case kCharRei:
        return kChildBattleBase + kSlotOffsetRei;
    case kCharMomo:
        return kChildBattleBase + kSlotOffsetMomo;
    case kCharPeco:
        return kChildBattleBase + kSlotOffsetPeco;
    case kCharRyuAdult:
        return kAdultRyuBattleSprite;
    case kCharNinaAdult:
        return kAdultNinaBattleSprite;
    case kCharRyuPajamas:
        return kPajamaRyuBattleSprite;
    case kCharWhelp:
        return kWhelpBattleSprite;
    default:
        return kChildBattleBase + (ident->character_id % kDragonFormSpriteCount);
    }
}

u32 BattleScene::TransformBattleAnimIndex(u32 form_id, u8 palette_id) noexcept {
    if (form_id == kWeretigerFormId) return kWeretigerBattleSprite;
    if (IsKaiserSplice(form_id)) return kKaiserBattleSprite;
    const u32 base = palette_id != 0u ? kDragonAltPaletteBase : kDragonBattleBase;
    return base + (form_id % kDragonFormSpriteCount);
}

f32 BattleScene::SampleTerrainHeight(f32 x, f32 z) const noexcept {
    if (m_field == nullptr || m_field->width == 0u || m_field->height == 0u || m_field->corner_heights.empty()) {
        return m_setup.field_origin.y;
    }
    const i32 tx = std::clamp(static_cast<i32>(std::floor(x)), 0, static_cast<i32>(m_field->width) - 1);
    const i32 tz = std::clamp(static_cast<i32>(std::floor(z)), 0, static_cast<i32>(m_field->height) - 1);
    const usize idx = static_cast<usize>(tz) * m_field->width + static_cast<usize>(tx);
    if (idx >= m_field->corner_heights.size()) return m_setup.field_origin.y;
    const auto& ch = m_field->corner_heights[idx];
    return (ch[0] + ch[1] + ch[2] + ch[kTerrainCornerLastIndex]) * kTerrainCornerAvgScale;
}

void BattleScene::LayoutFormationPositions() noexcept {
    const FormationLayout3D& spec = CombatResolver::FormationSpec(m_formation);
    const EncounterLayout layout{};
    const EncounterLayout::Point origin{static_cast<f64>(m_setup.field_origin.x),
                                        static_cast<f64>(m_setup.field_origin.z)};
    const u32 facing = YawToFacingQuadrant(m_setup.field_yaw_rad);
    std::vector<EncounterLayout::Point> placed_allies{};
    std::vector<EncounterLayout::Point> placed_enemies{};

    for (BattleActorSlot& slot : m_actor_slots) {
        if (slot.is_ally) {
            const usize i = std::min<usize>(slot.slot_index, battle::kMaxPartySlots - 1u);
            const EncounterLayout::Point offset{static_cast<f64>(spec.offset_x[i] + kAllyOriginShiftX),
                                                static_cast<f64>(spec.offset_z[i])};
            EncounterLayout::Point at = origin;
            const auto clear = [&](EncounterLayout::Point candidate) {
                return EncounterLayout::clear(
                    static_cast<u32>(placed_allies.size()), static_cast<u32>(placed_allies.size()),
                    [](u32) { return true; }, [&](u32 idx) { return PointsSeparated(candidate, placed_allies[idx]); });
            };
            (void)layout.Party(at, origin, offset, facing, true, clear);
            placed_allies.push_back(at);
            const auto wx = static_cast<f32>(at.x);
            const auto wz = static_cast<f32>(at.y);
            slot.world_pos = {wx, SampleTerrainHeight(wx, wz), wz};
        } else {
            const f32 count = static_cast<f32>(std::max<usize>(1u, m_enemies.size()));
            const f32 centered = static_cast<f32>(slot.slot_index) - (count - 1.0f) * 0.5f;
            const EncounterLayout::Point offset{0.0, static_cast<f64>(centered * kEnemyRankSpacingZ)};
            EncounterLayout::Point chosen{origin.x + layout.enemy_advance, origin.y + offset.y};
            const auto clear = [&](EncounterLayout::Point candidate) {
                const bool ok = EncounterLayout::clear(
                    static_cast<u32>(placed_enemies.size()), static_cast<u32>(placed_enemies.size()),
                    [](u32) { return true; }, [&](u32 idx) { return PointsSeparated(candidate, placed_enemies[idx]); });
                if (ok) chosen = candidate;
                return ok;
            };
            (void)layout.Enemy(origin, offset, facing, kEnemySpiralProbes, EnemySpiralOffset, clear);
            placed_enemies.push_back(chosen);
            const auto wx = static_cast<f32>(chosen.x);
            const auto wz = static_cast<f32>(chosen.y);
            slot.world_pos = {wx, SampleTerrainHeight(wx, wz), wz};
        }
    }
}

void BattleScene::SpawnEnemyEntities(entt::registry& reg, Span<const Enemy> enemies) {
    const auto trial = systems::EvalDragonTrialProfile(m_setup.options.dragon_trial);
    const f64 hp_mul = trial.hp_mul * std::max(kMinEnemyHpScale, m_setup.options.enemy_hp_scale);
    for (usize i = 0u; i < enemies.size(); ++i) {
        const Enemy& def = enemies[i];
        const entt::entity e = reg.create();
        m_owned_enemies.push_back(e);
        m_enemies.push_back(e);
        m_enemy_defs.push_back(def);

        const i64 scaled_hp = ScaleEnemyStat(def.hp, hp_mul, 1);
        const i64 scaled_ap = ScaleEnemyStat(static_cast<i32>(def.ap), trial.ap_mul, 0);
        reg.emplace<systems::BaseAttributes>(
            e,
            systems::BaseAttributes{
                .level = static_cast<i64>(std::max(1u, def.level)),
                .max_hp = scaled_hp,
                .max_ap = scaled_ap,
                .power = ScaleEnemyStat(def.pwr, trial.core_stat_mul, 1),
                .defense = ScaleEnemyStat(def.def, trial.def_mul, 0),
                .agility = ScaleEnemyStat(def.agl, trial.agi_mul, 1),
                .intelligence = ScaleEnemyStat(static_cast<i32>(std::max(1u, def.intellect)), trial.core_stat_mul, 1),
            });
        reg.emplace<systems::Vitals>(e, systems::Vitals{.hp = scaled_hp, .ap = scaled_ap});
        reg.emplace<Combatant>(
            e, Combatant{.slot = static_cast<u32>(i), .enemy_id = def.id, .is_ally = false, .is_boss = def.boss});
        ElementalAffinity aff{};
        aff.resistance.fill(2u);
        for (usize r = 0u; r < std::min(aff.resistance.size(), def.resistances.size()); ++r) {
            aff.resistance[r] = def.resistances[r];
        }
        reg.emplace<ElementalAffinity>(e, aff);
        reg.emplace<CombatFlags>(e, CombatFlags{.undead = aff.resistance[kHolyResistIndex] == 0u,
                                                .boss = def.boss,
                                                .can_counter = (def.action_flags & kEnemyEventReprisalBit) != 0u,
                                                .enemy_id = def.id});
        systems::MarkStatsDirty(reg, e);

        m_actor_slots.push_back(BattleActorSlot{
            .entity = e,
            .is_ally = false,
            .anim_index = def.sprite_id,
            .enemy_id = def.id,
            .slot_index = static_cast<u32>(i),
        });
    }
}

void BattleScene::Enter(entt::registry& reg, const GameContent* content, const FieldMap* field,
                        const BattleSetup& setup, sim::EventBus* bus) {
    Exit(reg);
    m_content = content;
    m_field = field;
    m_resolver.SetActiveField(field);
    m_setup = setup;
    m_formation = setup.formation;
    m_rng = sim::DeterministicRng{setup.rng_seed, setup.options.rng_mode};
    m_damage_fx.Clear();
    m_spell_playback.Reset();
    m_ring.Reset();
    m_scheduler.Reset(setup.preemptive, setup.ambush);
    m_escape_attempts = 0u;
    m_boss_phase_tier = 1u;
    m_boss_ending = {};
    m_boss_end_battle = {};

    systems::RegisterStatReactors(reg);
    if (content != nullptr) {
        m_masters.HydrateFromCatalog(content->catalog);
        m_dragons.HydrateFromCatalog(content->catalog);
    }

    m_allies.assign(setup.party_entities.begin(), setup.party_entities.end());
    m_party_slugs.assign(setup.party_slugs.begin(), setup.party_slugs.end());

    for (usize i = 0u; i < m_allies.size(); ++i) {
        const entt::entity a = m_allies[i];
        if (a == entt::null || !reg.valid(a)) continue;
        auto& comb = reg.get_or_emplace<Combatant>(a, Combatant{.slot = static_cast<u32>(i), .is_ally = true});
        comb.slot = static_cast<u32>(i);
        comb.is_ally = true;
        comb.guarding = false;
        comb.observing = false;
        comb.escaped = false;
        systems::MarkStatsDirty(reg, a);
        const auto* ident = reg.try_get<CharacterIdentity>(a);
        m_actor_slots.push_back(BattleActorSlot{
            .entity = a,
            .is_ally = true,
            .anim_index = PartyBattleAnimIndex(ident, static_cast<u32>(i)),
            .slot_index = static_cast<u32>(i),
        });
    }

    SpawnEnemyEntities(reg, setup.enemies);
    CombatResolver::ApplyFormationBonuses(reg, m_allies, m_formation);
    (void)systems::ResolveDirtyStats(reg);
    LayoutFormationPositions();

    m_camera_target = {m_setup.field_origin.x + kCameraTargetOffsetX,
                       SampleTerrainHeight(m_setup.field_origin.x, m_setup.field_origin.z) + kCameraTargetOffsetY,
                       m_setup.field_origin.z};
    m_camera_yaw_rad = m_setup.field_yaw_rad + kCameraYawOffsetRad;
    m_camera_pitch_rad = kDefaultBattlePitch;
    m_camera_distance = kDefaultBattleDistance;
    ++m_camera_cut_epoch;

    m_status = BattleStatus{
        .active = true,
        .phase = setup.ambush ? RoundPhase::OrderTurns : RoundPhase::CommandCommit,
    };
    m_scheduler.SetPhase(m_status.phase);
    m_ring.SetTargetPool(m_enemies);

    if (bus != nullptr) {
        bus->Emit<BattleStarted>(BattleStarted{
            .area_index = setup.area_index,
            .encounter_slot = setup.encounter_slot,
            .scripted = setup.scripted,
            .preemptive = setup.preemptive,
            .ambush = setup.ambush,
        });
    }
}

void BattleScene::Exit(entt::registry& reg) noexcept {
    for (const entt::entity e : m_owned_enemies) {
        if (reg.valid(e)) reg.destroy(e);
    }
    m_owned_enemies.clear();
    m_allies.clear();
    m_enemies.clear();
    m_enemy_defs.clear();
    m_party_slugs.clear();
    m_actor_slots.clear();
    m_committed_allies.clear();
    m_committed_commands.clear();
    m_pending_sound_cues.clear();
    m_damage_fx.Clear();
    m_spell_playback.Reset();
    m_pending_spell = {};
    m_submenu = {};
    m_spell_flash_active = false;
    m_spell_flash_color = {1.0f, 1.0f, 1.0f, 0.0f};
    m_resolver.SetActiveField(nullptr);
    m_resolver.ClearPendingGenes();
    m_field = nullptr;
    m_status = {};
}

void BattleScene::HandleDragonTransformed(const entt::registry& reg, const DragonTransformed& ev) noexcept {
    BattleActorSlot* slot = FindActorSlot(ev.actor);
    if (slot == nullptr || !slot->is_ally) return;
    if (!ev.active) {
        const auto* ident = reg.try_get<CharacterIdentity>(ev.actor);
        slot->anim_index = PartyBattleAnimIndex(ident, slot->slot_index);
        return;
    }
    u8 palette = 0u;
    if (ev.form_id < kDragonSpliceCount) {
        palette = m_dragons.Splice(static_cast<DragonSpliceId>(ev.form_id)).palette_id;
    }
    slot->anim_index = TransformBattleAnimIndex(ev.form_id, palette);
}

void BattleScene::SyncAllAllySprites(const entt::registry& reg) noexcept {
    for (BattleActorSlot& slot : m_actor_slots) {
        if (!slot.is_ally || !reg.valid(slot.entity)) continue;
        const auto* form = reg.try_get<DragonForm>(slot.entity);
        if (form != nullptr && form->active) {
            const u32 fid = form->weretiger ? kWeretigerFormId : form->form_id;
            u8 palette = 0u;
            if (!form->weretiger && fid < kDragonSpliceCount) {
                palette = m_dragons.Splice(static_cast<DragonSpliceId>(fid)).palette_id;
            }
            slot.anim_index = TransformBattleAnimIndex(fid, palette);
        } else {
            const auto* ident = reg.try_get<CharacterIdentity>(slot.entity);
            slot.anim_index = PartyBattleAnimIndex(ident, slot.slot_index);
        }
    }
}

void BattleScene::SetFormation(entt::registry& reg, FormationId formation) {
    m_formation = formation;
    CombatResolver::ApplyFormationBonuses(reg, m_allies, m_formation);
    LayoutFormationPositions();
    ++m_camera_cut_epoch;
}

entt::entity BattleScene::ActiveCommandActor(const entt::registry& reg) const noexcept {
    for (const entt::entity ally : m_allies) {
        if (ally == entt::null || !reg.valid(ally)) continue;
        const auto* v = reg.try_get<systems::Vitals>(ally);
        if (v == nullptr || !v->Alive()) continue;
        if (std::ranges::find(m_committed_allies, ally) == m_committed_allies.end()) return ally;
    }
    return entt::null;
}

BattleSubmenuEntry MakeAbilitySubmenuEntry(const GameContent* content, u32 ability_id, i64 cur_ap) {
    Str label = "Skill " + std::to_string(ability_id);
    u32 cost = 0u;
    if (content != nullptr) {
        const auto it =
            std::ranges::find_if(content->abilities, [ability_id](const Ability& a) { return a.id == ability_id; });
        if (it != content->abilities.end()) {
            if (!it->name.empty()) label = it->name;
            cost = it->cost;
        }
    }
    return BattleSubmenuEntry{
        .id = ability_id, .label = std::move(label), .cost = cost, .enabled = std::cmp_greater_equal(cur_ap, cost)};
}

[[nodiscard]] bool CanOpenDragonSubmenu(const CharacterIdentity* ident, const DragonForm* form) noexcept {
    const bool is_ryu =
        ident != nullptr && (ident->character_id == kCharRyuYoung || ident->character_id == kCharRyuAdult);
    return is_ryu && (form == nullptr || !form->active);
}

void BattleScene::PopulateAbilitySubmenu(const entt::registry& reg, entt::entity actor) {
    const auto* vitals = reg.try_get<systems::Vitals>(actor);
    const i64 cur_ap = vitals != nullptr ? vitals->ap : 0;
    const auto* form = reg.try_get<DragonForm>(actor);
    const auto* ident = reg.try_get<CharacterIdentity>(actor);
    if (CanOpenDragonSubmenu(ident, form)) {
        m_submenu.entries.push_back(
            BattleSubmenuEntry{.id = kDragonGeneMenuSentinel, .label = "Dragon", .cost = 0u, .enabled = true});
    }
    if (form != nullptr && form->active && !form->weretiger && form->form_id < kDragonSpliceCount) {
        const DragonSpliceDef& splice = m_dragons.Splice(static_cast<DragonSpliceId>(form->form_id));
        for (u8 i = 0u; i < splice.ability_count && i < kDragonMaxAbilities; ++i) {
            m_submenu.entries.push_back(MakeAbilitySubmenuEntry(m_content, splice.abilities[i], cur_ap));
        }
        return;
    }
    if (const auto* book = reg.try_get<SkillBook>(actor)) {
        for (const u32 sid : book->learned_skills) {
            m_submenu.entries.push_back(MakeAbilitySubmenuEntry(m_content, sid, cur_ap));
        }
    }
}

void BattleScene::PopulateDragonGeneSubmenu() {
    for (usize i = 0u; i < kDragonGeneCount; ++i) {
        const auto gid = static_cast<GeneId>(i);
        const DragonGeneDef& gene = m_dragons.Gene(gid);
        Str label = gene.name.empty() ? Str{GeneDisplayName(gid)} : gene.name;
        m_submenu.entries.push_back(
            BattleSubmenuEntry{.id = static_cast<u32>(i), .label = std::move(label), .cost = gene.ap_cost});
    }
}

void BattleScene::PopulateItemSubmenu() {
    if (m_content == nullptr) return;
    for (const Item& item : m_content->items) {
        m_submenu.entries.push_back(BattleSubmenuEntry{.id = item.id, .label = item.name, .cost = 0u});
    }
}

void BattleScene::PopulateFormationSubmenu() {
    for (usize i = 0u; i < battle::kFormationCount; ++i) {
        const auto fid = static_cast<FormationId>(i);
        m_submenu.entries.push_back(
            BattleSubmenuEntry{.id = static_cast<u32>(i), .label = Str{CombatResolver::FormationName(fid)}});
    }
}

void BattleScene::PopulateEquipSubmenu(const entt::registry& reg, entt::entity actor) {
    if (m_inventory != nullptr) {
        for (const entt::entity item_ent : m_inventory->unique_items) {
            if (!reg.valid(item_ent)) continue;
            const auto* unique = reg.try_get<systems::UniqueItem>(item_ent);
            if (unique == nullptr) continue;
            m_submenu.entries.push_back(
                BattleSubmenuEntry{.id = static_cast<u32>(item_ent), .label = unique->display_name});
        }
        return;
    }
    if (const auto* gear = reg.try_get<systems::EquippedGear>(actor)) {
        for (const auto& entry : gear->slots) {
            m_submenu.entries.push_back(BattleSubmenuEntry{.id = static_cast<u32>(entry.item_entity), .label = "Slot"});
        }
    }
}

bool BattleScene::OpenSubmenu(const entt::registry& reg, BattleSubmenuKind kind, entt::entity actor) {
    if (kind == BattleSubmenuKind::None) {
        CloseSubmenu();
        return false;
    }
    const entt::entity resolved_actor = actor != entt::null ? actor : ActiveCommandActor(reg);
    m_submenu = BattleSubmenuState{.kind = kind, .actor = resolved_actor};
    switch (kind) {
    case BattleSubmenuKind::Ability:
        PopulateAbilitySubmenu(reg, resolved_actor);
        break;
    case BattleSubmenuKind::DragonGene:
        PopulateDragonGeneSubmenu();
        break;
    case BattleSubmenuKind::Item:
        PopulateItemSubmenu();
        break;
    case BattleSubmenuKind::Formation:
        PopulateFormationSubmenu();
        break;
    case BattleSubmenuKind::Equip:
        PopulateEquipSubmenu(reg, resolved_actor);
        break;
    case BattleSubmenuKind::None:
        break;
    }
    return true;
}

void BattleScene::CloseSubmenu() noexcept {
    m_submenu = {};
}

bool BattleScene::CancelPreviousCommand(entt::registry& reg, sim::EventBus* bus) noexcept {
    (void)reg;
    (void)bus;
    if (m_committed_allies.empty()) return false;
    const entt::entity prev = m_committed_allies.back();
    m_committed_allies.pop_back();
    const auto it = std::ranges::find_if(m_committed_commands, [prev](const auto& p) { return p.first == prev; });
    if (it != m_committed_commands.end()) m_committed_commands.erase(it);
    m_ring.Reset();
    return true;
}

RingResult BattleScene::ConfirmSubmenuEntry(entt::registry& reg, sim::EventBus* bus) {
    if (m_submenu.entries.empty()) {
        CloseSubmenu();
        return {};
    }
    const BattleSubmenuEntry& entry = m_submenu.entries[std::min(m_submenu.cursor, m_submenu.entries.size() - 1u)];
    switch (m_submenu.kind) {
    case BattleSubmenuKind::Ability:
        if (entry.id == kDragonGeneMenuSentinel) {
            (void)OpenSubmenu(reg, BattleSubmenuKind::DragonGene, m_submenu.actor);
            return {};
        }
        if (!entry.enabled) return {};
        m_ring.SetSelectedAbility(entry.id);
        CloseSubmenu();
        return {};
    case BattleSubmenuKind::DragonGene:
        if (m_submenu.selected_genes.size() < kDragonMaxGenes) {
            m_submenu.selected_genes.push_back(static_cast<GeneId>(entry.id));
        }
        if (m_submenu.selected_genes.size() >= kDragonMaxGenes) {
            const entt::entity actor = m_submenu.actor;
            m_resolver.SetPendingGenes(m_submenu.selected_genes);
            CloseSubmenu();
            (void)CommitCommand(reg, actor, CommandChoice{.kind = ActionKind::Dragon, .target = actor}, bus);
            return RingResult{.committed = true, .choice = {.kind = ActionKind::Dragon, .target = actor}};
        }
        return {};
    case BattleSubmenuKind::Item:
        m_ring.SetSelectedItem(entry.id);
        CloseSubmenu();
        return {};
    case BattleSubmenuKind::Formation:
        SetFormation(reg, static_cast<FormationId>(entry.id));
        CloseSubmenu();
        return {};
    case BattleSubmenuKind::Equip:
        if (m_inventory != nullptr && m_submenu.actor != entt::null) {
            (void)systems::EquipUniqueItem(reg, m_submenu.actor, *m_inventory, "weapon"_id,
                                           static_cast<entt::entity>(entry.id));
        }
        CloseSubmenu();
        return {};
    case BattleSubmenuKind::None:
        return {};
    }
    return {};
}

RingResult BattleScene::HandleSubmenuInput(entt::registry& reg, const RingInput& input, sim::EventBus* bus) {
    if (input.cancel) {
        if (m_submenu.kind == BattleSubmenuKind::DragonGene && !m_submenu.selected_genes.empty()) {
            const entt::entity actor = m_submenu.actor;
            m_resolver.SetPendingGenes(m_submenu.selected_genes);
            CloseSubmenu();
            (void)CommitCommand(reg, actor, CommandChoice{.kind = ActionKind::Dragon, .target = actor}, bus);
            return RingResult{.committed = true, .choice = {.kind = ActionKind::Dragon, .target = actor}};
        }
        CloseSubmenu();
        return {};
    }
    if (!m_submenu.entries.empty()) {
        const usize n = m_submenu.entries.size();
        if (input.up || input.left) m_submenu.cursor = (m_submenu.cursor + n - 1u) % n;
        if (input.down || input.right) m_submenu.cursor = (m_submenu.cursor + 1u) % n;
    }
    if (input.confirm) return ConfirmSubmenuEntry(reg, bus);
    return {};
}

RingResult BattleScene::HandleRingInput(entt::registry& reg, const RingInput& input, sim::EventBus* bus) {
    if (!m_status.active || m_scheduler.Phase() != RoundPhase::CommandCommit) return {};
    if (SubmenuOpen()) return HandleSubmenuInput(reg, input, bus);

    m_ring.SetTargetPool(m_enemies);
    const RingResult res = m_ring.HandleInput(input);
    if (res.toggle_auto_battle) m_status.auto_battle = !m_status.auto_battle;
    if (res.open_ability_menu) (void)OpenSubmenu(reg, BattleSubmenuKind::Ability);
    if (res.open_item_menu) (void)OpenSubmenu(reg, BattleSubmenuKind::Item);
    if (res.open_formation_menu) (void)OpenSubmenu(reg, BattleSubmenuKind::Formation);
    if (res.open_equip_menu) (void)OpenSubmenu(reg, BattleSubmenuKind::Equip);
    if (res.cancelled_member) (void)CancelPreviousCommand(reg, bus);
    if (res.committed) {
        const entt::entity actor = ActiveCommandActor(reg);
        if (actor != entt::null) (void)CommitCommand(reg, actor, res.choice, bus);
    }
    return res;
}

bool BattleScene::AllAlliesCommitted(const entt::registry& reg) const noexcept {
    return std::ranges::all_of(m_allies, [this, &reg](entt::entity a) {
        if (a == entt::null || !reg.valid(a)) return true;
        const auto* v = reg.try_get<systems::Vitals>(a);
        if (v == nullptr || !v->Alive()) return true;
        return std::ranges::find(m_committed_allies, a) != m_committed_allies.end();
    });
}

void BattleScene::QueueEnemyCommands(const entt::registry& reg) {
    std::array<bool, kDefaultFormationPartyWidth> alive_slots{false, false, false};
    for (usize i = 0u; i < m_allies.size() && i < kDefaultFormationPartyWidth; ++i) {
        const auto* v = reg.try_get<systems::Vitals>(m_allies[i]);
        alive_slots[i] = v != nullptr && v->Alive();
    }
    const auto living_count = static_cast<u8>(std::min<usize>(m_allies.size(), kDefaultFormationPartyWidth));
    for (usize i = 0u; i < m_enemies.size(); ++i) {
        const entt::entity e = m_enemies[i];
        const auto* v = reg.try_get<systems::Vitals>(e);
        if (v == nullptr || !v->Alive()) continue;
        const Enemy& def = m_enemy_defs[i];
        const auto* st = reg.try_get<StatusAilments>(e);
        const auto* fl = reg.try_get<CombatFlags>(e);
        const f64 hp_ratio = EnemyHpRatio(reg, e);
        const Span<const u32> skill_pool =
            def.tactics.skills.empty() ? Span<const u32>{def.skills} : Span<const u32>{def.tactics.skills};
        const u8 event_flags = def.action_flags != 0u ? BossAi::DecodeEnemyEventFlags(def.action_flags)
                                                      : static_cast<u8>(kDefaultEnemyEventFlags);
        const EnemyActionDecision dec = BossAi::ChooseAction(
            EnemyTacticsContext{
                .pattern_id = static_cast<u8>(def.tactics.pattern),
                .event_flags = event_flags,
                .intelligence = static_cast<i64>(def.intellect),
                .confused = st != nullptr && (st->mask & kBattleStatusConfused) != 0u,
                .charging = fl != nullptr && fl->charging,
                .turn_number = m_scheduler.RoundNumber(),
                .hp_ratio = hp_ratio,
                .formation_id = static_cast<u8>(m_formation),
                .living_party_count = living_count,
                .party_slot_alive = alive_slots,
                .skill_pool = skill_pool,
            },
            m_rng);
        CommandChoice choice = DecisionToCommand(dec, m_allies);
        if (def.boss && m_boss_phase_tier >= kMinBossPhaseForSignature) {
            const BossPhaseHint hint = BossAi::EvaluatePhaseHint(def.special_id, hp_ratio);
            if (hint.escalate_aoe && choice.kind == ActionKind::Ability) choice.target_all = true;
        }
        m_committed_commands.emplace_back(e, choice);
    }
}

std::vector<RoundCombatantInput> BattleScene::BuildTurnInputs(const entt::registry& reg) const {
    std::vector<RoundCombatantInput> inputs{};
    const auto append_actor = [&](entt::entity entity, bool is_ally) {
        if (!reg.valid(entity)) return;
        const auto* v = reg.try_get<systems::Vitals>(entity);
        const auto* r = reg.try_get<systems::ResolvedAttributes>(entity);
        const auto* st = reg.try_get<StatusAilments>(entity);
        ActionKind kind = ActionKind::Attack;
        if (is_ally) {
            const auto it =
                std::ranges::find_if(m_committed_commands, [entity](const auto& p) { return p.first == entity; });
            if (it != m_committed_commands.end()) kind = it->second.kind;
        }
        inputs.push_back(RoundCombatantInput{
            .entity = entity,
            .is_ally = is_ally,
            .alive = v != nullptr && v->Alive(),
            .status_mask = static_cast<u16>(st != nullptr ? st->mask : 0u),
            .level = r != nullptr ? r->level : 1,
            .agility = r != nullptr ? r->agility : kDefaultCombatantAgility,
            .command_kind = kind,
        });
    };
    for (const entt::entity a : m_allies) append_actor(a, true);
    for (const entt::entity e : m_enemies) append_actor(e, false);
    return inputs;
}

bool BattleScene::CommitCommand(entt::registry& reg, entt::entity actor, const CommandChoice& choice,
                                sim::EventBus* bus, const sim::RulePipelineRegistry* rules) {
    if (!m_status.active || actor == entt::null || !reg.valid(actor)) return false;
    m_committed_allies.push_back(actor);
    m_committed_commands.emplace_back(actor, choice);
    if (bus != nullptr) {
        bus->Emit<CommandCommitted>(CommandCommitted{.actor = actor, .choice = choice});
    }
    if (!AllAlliesCommitted(reg)) return true;

    QueueEnemyCommands(reg);
    const std::vector<RoundCombatantInput> inputs = BuildTurnInputs(reg);
    m_scheduler.BuildRoundOrder(inputs,
                                TurnOrderOptions{
                                    .ex_turn_enabled = true,
                                    .rng_mode = m_setup.options.rng_mode,
                                },
                                m_rng, rules);
    m_status.round_number = m_scheduler.RoundNumber();
    m_status.phase = m_scheduler.Phase();
    return true;
}

BattleActorSlot* BattleScene::FindActorSlot(entt::entity e) noexcept {
    const auto it = std::ranges::find_if(m_actor_slots, [e](const BattleActorSlot& s) { return s.entity == e; });
    return it != m_actor_slots.end() ? &(*it) : nullptr;
}

bool BattleScene::AnyAlive(const entt::registry& reg, Span<const entt::entity> team) noexcept {
    return std::ranges::any_of(team, [&reg](entt::entity e) {
        if (e == entt::null || !reg.valid(e)) return false;
        const auto* v = reg.try_get<systems::Vitals>(e);
        return v != nullptr && v->Alive();
    });
}

CommandChoice BattleScene::ResolveActorTurnChoice(const entt::registry& reg, entt::entity actor) {
    const auto it = std::ranges::find_if(m_committed_commands, [actor](const auto& p) { return p.first == actor; });
    CommandChoice choice = it != m_committed_commands.end() ? it->second : CommandChoice{.kind = ActionKind::Attack};
    const auto* saved = reg.try_get<DragonSavedState>(actor);
    if (saved == nullptr || !saved->active || !saved->berserk) return choice;

    std::vector<BerserkTargetCandidate> cands{};
    for (const auto& s : m_actor_slots) {
        const auto* v = reg.try_get<systems::Vitals>(s.entity);
        cands.push_back({s.entity, s.is_ally, v != nullptr && v->Alive()});
    }
    return CommandChoice{.kind = ActionKind::Attack, .target = DragonSystem::SelectBerserkTarget(cands, m_rng)};
}

void BattleScene::EvaluateBossPhasesAndReactions(entt::registry& reg, entt::entity attacker, bool hit_by_magic,
                                                 bool hit_by_physical, sim::EventBus* bus,
                                                 const sim::RulePipelineRegistry* rules) {
    const bool ally_fainted = !std::ranges::all_of(m_enemies, [&reg](entt::entity e) {
        const auto* v = reg.try_get<systems::Vitals>(e);
        return v != nullptr && v->Alive();
    });
    for (usize i = 0u; i < m_enemies.size(); ++i) {
        const Enemy& def = m_enemy_defs[i];
        if (!def.boss) continue;
        const f64 ratio = EnemyHpRatio(reg, m_enemies[i]);
        const auto phase = BossAi::UpdateBossPhase(m_enemies[i], def.special_id, m_boss_phase_tier, ratio, bus);
        m_boss_phase_tier = phase.current_tier;
        if (def.reactions.empty()) continue;
        const BossReactionEvent rx = BossAi::EvaluateReactions(def.reactions, ratio, m_scheduler.RoundNumber(),
                                                               hit_by_magic, hit_by_physical, ally_fainted, m_rng);
        if (rx.triggered && rx.skill_id != 0u && rx.counter_attack && attacker != entt::null) {
            const CommandChoice counter{.kind = ActionKind::Ability, .action_id = rx.skill_id, .target = attacker};
            (void)m_resolver.ResolveAction(reg, m_content, m_enemies[i], counter, m_allies, m_enemies, m_formation,
                                           m_escape_attempts, m_setup.scripted, m_setup.options, m_rng, bus,
                                           &m_damage_fx, rules);
        }
    }
}

void BattleScene::ResolveAndApplyAction(entt::registry& reg, entt::entity actor, const CommandChoice& choice,
                                        sim::EventBus* bus, const sim::RulePipelineRegistry* rules) {
    const ActionOutcome outcome =
        m_resolver.ResolveAction(reg, m_content, actor, choice, m_allies, m_enemies, m_formation, m_escape_attempts,
                                 m_setup.scripted, m_setup.options, m_rng, bus, &m_damage_fx, rules);
    if (BattleActorSlot* s = FindActorSlot(actor)) s->attacking = true;
    if (choice.target != entt::null && outcome.hit) {
        if (BattleActorSlot* ts = FindActorSlot(choice.target)) ts->flash_timer = kHitFlashDuration;
    }
    if (outcome.transformed || choice.kind == ActionKind::Dragon) SyncAllAllySprites(reg);
    if (outcome.escape.escaped) {
        m_status.escaped = true;
        m_status.finished = true;
        m_status.active = false;
        m_status.phase = RoundPhase::Finished;
        if (bus != nullptr) bus->Emit<BattleEnded>(BattleEnded{.escaped = true});
        return;
    }
    const bool hit_by_magic = choice.kind == ActionKind::Ability || choice.kind == ActionKind::Dragon;
    const bool hit_by_phys = choice.kind == ActionKind::Attack;
    EvaluateBossPhasesAndReactions(reg, actor, hit_by_magic, hit_by_phys, bus, rules);
    EvaluateOutcome(reg, bus, rules);
}

void BattleScene::ResolvePendingSpellImpact(entt::registry& reg, sim::EventBus* bus,
                                            const sim::RulePipelineRegistry* rules) {
    if (!m_pending_spell.active) return;
    ++m_pending_spell.hits_applied;
    ResolveAndApplyAction(reg, m_pending_spell.actor, m_pending_spell.choice, bus, rules);
}

void BattleScene::ExecuteNextTurn(entt::registry& reg, sim::EventBus* bus, const sim::RulePipelineRegistry* rules) {
    const auto next = m_scheduler.PopNextTurn(bus);
    if (!next.has_value()) {
        AdvanceRoundEnd(reg, bus, rules);
        return;
    }
    const entt::entity actor = next->actor;
    if (!reg.valid(actor)) return;
    if (const auto* v = reg.try_get<systems::Vitals>(actor); v == nullptr || !v->Alive()) return;

    if (next->is_ally) {
        (void)DragonSystem::StepUpkeep(reg, actor, bus, rules);
        SyncAllAllySprites(reg);
    }

    const CommandChoice choice = ResolveActorTurnChoice(reg, actor);
    if (choice.kind == ActionKind::Escape) ++m_escape_attempts;

    if (choice.kind == ActionKind::Ability || choice.kind == ActionKind::Dragon) {
        if (const SpellTimelineDef* tl = m_spells.Find(static_cast<u16>(choice.action_id))) {
            m_pending_spell = PendingSpellAction{.active = true, .actor = actor, .choice = choice, .hits_applied = 0u};
            m_spell_playback.Start(*tl);
            return;
        }
    }
    ResolveAndApplyAction(reg, actor, choice, bus, rules);
}

void BattleScene::AdvanceRoundEnd(entt::registry& reg, sim::EventBus* bus, const sim::RulePipelineRegistry* rules) {
    for (const BattleActorSlot& s : m_actor_slots) {
        const auto* st = reg.try_get<StatusAilments>(s.entity);
        if (st != nullptr && (st->mask & kBattleStatusPoisoned) != 0u) {
            (void)CombatResolver::ApplyPoisonTick(reg, s.entity, bus, &m_damage_fx, rules);
        }
    }
    m_committed_allies.clear();
    m_committed_commands.clear();
    EvaluateOutcome(reg, bus, rules);
    if (!m_status.finished) {
        m_scheduler.SetPhase(RoundPhase::CommandCommit);
        m_status.phase = RoundPhase::CommandCommit;
    }
}

void BattleScene::EvaluateOutcome(entt::registry& reg, sim::EventBus* bus, const sim::RulePipelineRegistry* rules) {
    if (m_status.finished) return;
    const bool has_boss = std::ranges::any_of(m_enemy_defs, [](const Enemy& d) { return d.boss; });
    if (!AnyAlive(reg, m_enemies)) {
        m_status.victory = true;
        m_status.finished = true;
        m_status.active = false;
        m_status.phase = RoundPhase::Finished;
        if (m_content != nullptr) {
            m_status.rewards = m_resolver.AwardVictory(reg, m_content->catalog, m_enemy_defs, m_allies, m_party_slugs,
                                                       m_setup.options, m_rng, bus, rules);
        }
        if (has_boss || m_setup.scripted) {
            m_boss_ending = BossAi::EvaluateEnding(m_setup.encounter_slot, BossRules::kBattleResultVictory, 0u);
            m_boss_end_battle = BossAi::EvaluateEndBattle(m_setup.encounter_slot);
        }
        if (bus != nullptr) {
            bus->Emit<BattleEnded>(BattleEnded{
                .victory = true,
                .xp = m_status.rewards.total_xp,
                .money = m_status.rewards.total_zenny,
            });
        }
        return;
    }
    if (!AnyAlive(reg, m_allies)) {
        m_status.party_wiped = true;
        m_status.finished = true;
        m_status.active = false;
        m_status.phase = RoundPhase::Finished;
        if (has_boss || m_setup.scripted) {
            m_boss_ending = BossAi::EvaluateEnding(m_setup.encounter_slot, 0u, 0u);
            m_boss_end_battle = BossAi::EvaluateEndBattle(m_setup.encounter_slot);
        }
        if (bus != nullptr) bus->Emit<BattleEnded>(BattleEnded{.party_wiped = true});
    }
}

void BattleScene::ApplySpellCameraCue(const SpellFrameCue& cue) noexcept {
    if (cue.camera_cut == SpellCameraCue::ZoomCaster) {
        m_camera_distance = kZoomBattleDistance;
        ++m_camera_cut_epoch;
    } else if (cue.camera_cut == SpellCameraCue::WideDramatic || cue.camera_cut == SpellCameraCue::OrbitSweep) {
        m_camera_distance = kWideBattleDistance;
        ++m_camera_cut_epoch;
    } else if (cue.camera_cut == SpellCameraCue::PanTargets) {
        m_camera_distance = kDefaultBattleDistance;
        ++m_camera_cut_epoch;
    }
    m_camera_shake = std::max(m_camera_shake, cue.shake_magnitude);
}

std::vector<u16> BattleScene::DrainSpellSoundCues() {
    std::vector<u16> out{};
    out.swap(m_pending_sound_cues);
    return out;
}

void BattleScene::StepSpellPlayback(entt::registry& reg, sim::EventBus* bus, const sim::RulePipelineRegistry* rules) {
    if (!m_spell_playback.Active()) return;
    const SpellFrameCue cue = m_spell_playback.StepFrame();
    ApplySpellCameraCue(cue);
    if (cue.trigger_sound) {
        m_last_spell_sound_cue = cue.sound_cue_id;
        m_pending_sound_cues.push_back(cue.sound_cue_id);
    }
    m_spell_flash_active = cue.flash_active;
    m_spell_flash_color = cue.flash_color;
    if (cue.trigger_impact && m_pending_spell.active) {
        ResolvePendingSpellImpact(reg, bus, rules);
    }
    if (cue.completed) {
        if (m_pending_spell.active && m_pending_spell.hits_applied == 0u) {
            ResolvePendingSpellImpact(reg, bus, rules);
        }
        m_pending_spell = {};
        m_spell_flash_active = false;
        m_camera_distance = kDefaultBattleDistance;
        ++m_camera_cut_epoch;
    }
}

void BattleScene::UpdateVisualTimers(f32 dt_sec) noexcept {
    m_ring.Step(dt_sec);
    m_damage_fx.Advance(static_cast<f64>(dt_sec));
    m_camera_shake = std::max(0.0f, m_camera_shake - dt_sec * kCameraShakeDecay);
    for (BattleActorSlot& slot : m_actor_slots) {
        slot.anim_time += dt_sec;
        slot.flash_timer = std::max(0.0f, slot.flash_timer - dt_sec * kFlashDecayRate);
        if (slot.attacking && slot.anim_time > kAttackAnimDuration) slot.attacking = false;
    }
}

void BattleScene::Step(entt::registry& reg, f64 dt_sec, sim::EventBus* bus, const sim::RulePipelineRegistry* rules) {
    if (!m_status.active) return;
    UpdateVisualTimers(static_cast<f32>(std::max(0.0, dt_sec)));
    StepSpellPlayback(reg, bus, rules);

    if (m_scheduler.Phase() == RoundPhase::OrderTurns) {
        QueueEnemyCommands(reg);
        m_scheduler.SetPhase(RoundPhase::ExecuteTurn);
    }
    if (m_scheduler.Phase() == RoundPhase::ExecuteTurn && !m_spell_playback.Active()) {
        ExecuteNextTurn(reg, bus, rules);
    } else if (m_scheduler.Phase() == RoundPhase::RoundEnd) {
        AdvanceRoundEnd(reg, bus, rules);
    }
}

u64 BattleScene::TextureIdForSlot(const BattleActorSlot& slot) noexcept {
    if (slot.is_ally) return kBattlePartyTexBaseId + static_cast<u64>(slot.anim_index);
    return kBattleEnemyTexBaseId + static_cast<u64>(slot.anim_index);
}

const sim::RenderImage* BattleScene::SampleSlotImage(const BattleActorSlot& slot) const noexcept {
    if (m_content == nullptr) return nullptr;
    const sim::RenderImage* sampled_image = nullptr;
    const auto& anims = slot.is_ally ? m_content->party_animations : m_content->enemy_animations;
    if (slot.anim_index < anims.size()) {
        const BattleAnimation& anim = anims[slot.anim_index];
        sampled_image = slot.attacking ? anim.attack.SampleAt(slot.anim_time) : anim.idle.SampleAt(slot.anim_time);
    }
    if (sampled_image != nullptr && sampled_image->width > 0u) return sampled_image;
    if (slot.is_ally) {
        if (slot.anim_index < m_content->sprites.size() && m_content->sprites[slot.anim_index].width > 0u) {
            return &m_content->sprites[slot.anim_index];
        }
        return nullptr;
    }
    if (slot.anim_index < m_content->enemies.size() && m_content->enemies[slot.anim_index].width > 0u) {
        return &m_content->enemies[slot.anim_index];
    }
    if (slot.enemy_id < m_content->enemies.size() && m_content->enemies[slot.enemy_id].width > 0u) {
        return &m_content->enemies[slot.enemy_id];
    }
    return nullptr;
}

openbof::CameraView BattleScene::BuildBattleCamera() const noexcept {
    const f32 shake_x =
        m_camera_shake > 0.0f ? std::sin(m_camera_yaw_rad * kCameraShakeFreq) * m_camera_shake * kCameraShakeAmp : 0.0f;
    return openbof::CameraView{
        .target = {m_camera_target.x + shake_x, m_camera_target.y, m_camera_target.z},
        .angles = {m_camera_pitch_rad, 0.0f, m_camera_yaw_rad},
        .rotation = {0.0f, 0.0f, 0.0f, 1.0f},
        .distance = m_camera_distance,
        .focal_length = OrbitCamera::kRetailFocalLength,
        .near_plane = OrbitCamera::kRetailNearPlane,
        .far_plane = OrbitCamera::kRetailFarPlane,
        .cut_epoch = m_camera_cut_epoch,
        .allow_widescreen = true,
    };
}

BattleRenderFrame BattleScene::BuildRenderFrame(const entt::registry& reg) const {
    BattleRenderFrame frame{};
    frame.camera = BuildBattleCamera();
    const Vec3 cam_forward{std::sin(m_camera_yaw_rad), 0.0f, std::cos(m_camera_yaw_rad)};
    struct SortedSprite {
        f32 depth = 0.0f;
        openbof::SpriteDraw sprite{};
        const sim::RenderImage* image = nullptr;
    };
    std::vector<SortedSprite> sorted{};
    sorted.reserve(m_actor_slots.size());

    for (const BattleActorSlot& slot : m_actor_slots) {
        const auto* v = reg.try_get<systems::Vitals>(slot.entity);
        if (v != nullptr && !v->Alive()) continue;
        const f32 depth = (slot.world_pos.x - m_camera_target.x) * cam_forward.x +
                          (slot.world_pos.z - m_camera_target.z) * cam_forward.z;
        const bool flashing = slot.flash_timer > kFlashActiveThreshold;
        const openbof::ColorRGBA color = flashing ? openbof::ColorRGBA{1.0f, kFlashTintG, kFlashTintB, 1.0f}
                                                  : openbof::ColorRGBA{1.0f, 1.0f, 1.0f, 1.0f};
        sorted.push_back(SortedSprite{
            .depth = depth,
            .sprite =
                openbof::SpriteDraw{
                    .position = ToEngineVec3(slot.world_pos),
                    .size = {slot.is_ally ? kAllySpriteWidth : kEnemySpriteWidth,
                             slot.is_ally ? kAllySpriteHeight : kEnemySpriteHeight},
                    .pivot = {0.5f, 1.0f},
                    .uv_min = {0.0f, 0.0f},
                    .uv_max = {1.0f, 1.0f},
                    .color = color,
                    .texture_id = TextureIdForSlot(slot),
                    .brightmap_id = 0u,
                    .layer = kSpriteLayerBattle,
                    .blend = openbof::kBlendAlpha,
                    .world_space = true,
                    .mirror = !slot.is_ally,
                    .depth_test = true,
                    .depth_write = false,
                    .flash = flashing,
                },
            .image = SampleSlotImage(slot),
        });
    }

    std::ranges::sort(sorted, [](const SortedSprite& a, const SortedSprite& b) { return a.depth > b.depth; });
    frame.sprites.reserve(sorted.size());
    frame.sprite_images.reserve(sorted.size());
    for (const auto& entry : sorted) {
        frame.sprites.push_back(entry.sprite);
        frame.sprite_images.push_back(entry.image);
    }
    return frame;
}

} // namespace bof3
