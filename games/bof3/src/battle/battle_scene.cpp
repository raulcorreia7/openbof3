#include "battle_scene.hpp"

#include <bof3/battle_damage.hpp>
#include <bof3/systems/enemy_scaling.hpp>
#include <bof3/systems/world_tier.hpp>

#include "camera/orbit_camera.hpp"

#include <algorithm>
#include <cmath>

namespace bof3 {
namespace {

constexpr f32 kEnemyRankOffsetX = 3.6f;
constexpr f32 kEnemyRankSpacingZ = 1.6f;
constexpr f32 kDefaultBattleDistance = 28.0f;
constexpr f32 kZoomBattleDistance = 19.2f;
constexpr f32 kWideBattleDistance = 36.0f;
constexpr f32 kDefaultBattlePitch = OrbitCamera::kRetailPitchRad;
constexpr f32 kAllySpriteHeight = 1.65f;
constexpr f32 kAllySpriteWidth = 1.15f;
constexpr f32 kEnemySpriteHeight = 1.85f;
constexpr f32 kEnemySpriteWidth = 1.65f;
constexpr f32 kFlashDecayRate = 4.0f;

[[nodiscard]] openbof::Float3 ToEngineVec3(Vec3 v) noexcept {
    return {v.x, v.y, v.z};
}

} // namespace

BattleScene::BattleScene() : m_growth(&m_masters), m_resolver(&m_spells, &m_dragons, &m_growth) {}

f32 BattleScene::SampleTerrainHeight(f32 x, f32 z) const noexcept {
    if (m_field == nullptr || m_field->width == 0u || m_field->height == 0u || m_field->corner_heights.empty()) {
        return m_setup.field_origin.y;
    }
    const i32 tx = std::clamp(static_cast<i32>(std::floor(x)), 0, static_cast<i32>(m_field->width) - 1);
    const i32 tz = std::clamp(static_cast<i32>(std::floor(z)), 0, static_cast<i32>(m_field->height) - 1);
    const usize idx = static_cast<usize>(tz) * m_field->width + static_cast<usize>(tx);
    if (idx >= m_field->corner_heights.size()) return m_setup.field_origin.y;
    const auto& ch = m_field->corner_heights[idx];
    return (ch[0] + ch[1] + ch[2] + ch[3]) * 0.25f;
}

void BattleScene::LayoutFormationPositions() noexcept {
    const FormationLayout3D& spec = CombatResolver::FormationSpec(m_formation);
    const f32 c = std::cos(m_setup.field_yaw_rad);
    const f32 s = std::sin(m_setup.field_yaw_rad);
    const auto rotate = [c, s](f32 lx, f32 lz) -> Vec3 { return {lx * c - lz * s, 0.0f, lx * s + lz * c}; };

    for (BattleActorSlot& slot : m_actor_slots) {
        if (slot.is_ally) {
            const usize i = std::min<usize>(slot.slot_index, battle::kMaxPartySlots - 1u);
            const Vec3 local = rotate(spec.offset_x[i] - 2.0f, spec.offset_z[i]);
            const f32 wx = m_setup.field_origin.x + local.x;
            const f32 wz = m_setup.field_origin.z + local.z;
            slot.world_pos = {wx, SampleTerrainHeight(wx, wz), wz};
        } else {
            const f32 count = static_cast<f32>(std::max<usize>(1u, m_enemies.size()));
            const f32 centered = static_cast<f32>(slot.slot_index) - (count - 1.0f) * 0.5f;
            const Vec3 local = rotate(kEnemyRankOffsetX, centered * kEnemyRankSpacingZ);
            const f32 wx = m_setup.field_origin.x + local.x;
            const f32 wz = m_setup.field_origin.z + local.z;
            slot.world_pos = {wx, SampleTerrainHeight(wx, wz), wz};
        }
    }
}

void BattleScene::SpawnEnemyEntities(entt::registry& reg, Span<const Enemy> enemies) {
    const auto trial = systems::EvalDragonTrialProfile(m_setup.options.dragon_trial);
    for (usize i = 0u; i < enemies.size(); ++i) {
        const Enemy& def = enemies[i];
        const entt::entity e = reg.create();
        m_owned_enemies.push_back(e);
        m_enemies.push_back(e);
        m_enemy_defs.push_back(def);

        const i64 scaled_hp =
            std::max<i64>(1, static_cast<i64>(std::llround(static_cast<f64>(std::max(1, def.hp)) * trial.hp_mul *
                                                           std::max(0.1, m_setup.options.enemy_hp_scale))));
        const i64 scaled_ap = std::max<i64>(0, static_cast<i64>(std::llround(static_cast<f64>(def.ap) * trial.ap_mul)));
        const i64 scaled_pwr = std::max<i64>(
            1, static_cast<i64>(std::llround(static_cast<f64>(std::max(1, def.pwr)) * trial.core_stat_mul)));
        const i64 scaled_def =
            std::max<i64>(0, static_cast<i64>(std::llround(static_cast<f64>(def.def) * trial.def_mul)));
        const i64 scaled_agl =
            std::max<i64>(1, static_cast<i64>(std::llround(static_cast<f64>(std::max(1, def.agl)) * trial.agi_mul)));
        const i64 scaled_int = std::max<i64>(
            1, static_cast<i64>(std::llround(static_cast<f64>(std::max(1u, def.intellect)) * trial.core_stat_mul)));

        reg.emplace<systems::BaseAttributes>(e, systems::BaseAttributes{
                                                    .level = static_cast<i64>(std::max(1u, def.level)),
                                                    .max_hp = scaled_hp,
                                                    .max_ap = scaled_ap,
                                                    .power = scaled_pwr,
                                                    .defense = scaled_def,
                                                    .agility = scaled_agl,
                                                    .intelligence = scaled_int,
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
        reg.emplace<CombatFlags>(e,
                                 CombatFlags{.undead = aff.resistance[5] == 0u, .boss = def.boss, .enemy_id = def.id});
        systems::MarkStatsDirty(reg, e);

        m_actor_slots.push_back(BattleActorSlot{
            .entity = e,
            .is_ally = false,
            .anim_index = def.id,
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
    m_setup = setup;
    m_formation = setup.formation;
    m_rng = sim::DeterministicRng{setup.rng_seed, setup.options.rng_mode};
    m_damage_fx.Clear();
    m_spell_playback.Reset();
    m_ring.Reset();
    m_scheduler.Reset(setup.preemptive, setup.ambush);
    m_escape_attempts = 0u;
    m_boss_phase_tier = 1u;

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
            .anim_index = ident != nullptr ? ident->character_id : static_cast<u32>(i),
            .slot_index = static_cast<u32>(i),
        });
    }

    SpawnEnemyEntities(reg, setup.enemies);
    CombatResolver::ApplyFormationBonuses(reg, m_allies, m_formation);
    (void)systems::ResolveDirtyStats(reg);
    LayoutFormationPositions();

    m_camera_target = {m_setup.field_origin.x + 0.8f,
                       SampleTerrainHeight(m_setup.field_origin.x, m_setup.field_origin.z) + 0.8f,
                       m_setup.field_origin.z};
    m_camera_yaw_rad = m_setup.field_yaw_rad + 0.65f;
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
    m_damage_fx.Clear();
    m_spell_playback.Reset();
    m_status = {};
}

void BattleScene::SetFormation(entt::registry& reg, FormationId formation) {
    m_formation = formation;
    CombatResolver::ApplyFormationBonuses(reg, m_allies, m_formation);
    LayoutFormationPositions();
    ++m_camera_cut_epoch;
}

RingResult BattleScene::HandleRingInput(entt::registry& reg, const RingInput& input, sim::EventBus* bus) {
    if (!m_status.active || m_scheduler.Phase() != RoundPhase::CommandCommit) return {};
    m_ring.SetTargetPool(m_enemies);
    const RingResult res = m_ring.HandleInput(input);
    if (res.toggle_auto_battle) m_status.auto_battle = !m_status.auto_battle;
    if (res.committed) {
        for (const entt::entity ally : m_allies) {
            if (std::ranges::find(m_committed_allies, ally) != m_committed_allies.end()) continue;
            (void)CommitCommand(reg, ally, res.choice, bus);
            break;
        }
    }
    return res;
}

bool BattleScene::AllAlliesCommitted(const entt::registry& reg) const noexcept {
    for (const entt::entity a : m_allies) {
        if (a == entt::null || !reg.valid(a)) continue;
        const auto* v = reg.try_get<systems::Vitals>(a);
        if (v == nullptr || !v->Alive()) continue;
        if (std::ranges::find(m_committed_allies, a) == m_committed_allies.end()) return false;
    }
    return true;
}

void BattleScene::QueueEnemyCommands(const entt::registry& reg) {
    std::array<bool, kDefaultFormationPartyWidth> alive_slots{false, false, false};
    for (usize i = 0u; i < m_allies.size() && i < 3u; ++i) {
        const auto* v = reg.try_get<systems::Vitals>(m_allies[i]);
        alive_slots[i] = v != nullptr && v->Alive();
    }
    for (usize i = 0u; i < m_enemies.size(); ++i) {
        const entt::entity e = m_enemies[i];
        const auto* v = reg.try_get<systems::Vitals>(e);
        if (v == nullptr || !v->Alive()) continue;
        const Enemy& def = m_enemy_defs[i];
        const EnemyActionDecision dec = m_boss_ai.ChooseAction(
            EnemyTacticsContext{
                .pattern_id = static_cast<u8>(def.tactics.pattern),
                .turn_number = m_scheduler.RoundNumber(),
                .formation_id = static_cast<u8>(m_formation),
                .living_party_count = static_cast<u8>(std::min<usize>(m_allies.size(), 3u)),
                .party_slot_alive = alive_slots,
                .skill_pool = def.skills,
            },
            m_rng);
        CommandChoice choice{};
        if (dec.kind == EnemyChoiceKind::Defend) {
            choice.kind = ActionKind::Defend;
        } else if (dec.kind == EnemyChoiceKind::Ability && dec.skill_id != 0u) {
            choice.kind = ActionKind::Ability;
            choice.action_id = dec.skill_id;
        } else {
            choice.kind = ActionKind::Attack;
        }
        const i32 slot = std::clamp(dec.target_party_slot, 0, static_cast<i32>(m_allies.size()) - 1);
        choice.target = m_allies.empty() ? entt::null : m_allies[static_cast<usize>(slot)];
        m_committed_commands.push_back({e, choice});
    }
}

bool BattleScene::CommitCommand(entt::registry& reg, entt::entity actor, const CommandChoice& choice,
                                sim::EventBus* bus, const sim::RulePipelineRegistry* rules) {
    if (!m_status.active || actor == entt::null || !reg.valid(actor)) return false;
    m_committed_allies.push_back(actor);
    m_committed_commands.push_back({actor, choice});
    if (bus != nullptr) {
        bus->Emit<CommandCommitted>(CommandCommitted{.actor = actor, .choice = choice});
    }
    if (!AllAlliesCommitted(reg)) return true;

    QueueEnemyCommands(reg);
    std::vector<RoundCombatantInput> inputs{};
    for (const entt::entity a : m_allies) {
        if (!reg.valid(a)) continue;
        const auto* v = reg.try_get<systems::Vitals>(a);
        const auto* r = reg.try_get<systems::ResolvedAttributes>(a);
        const auto* st = reg.try_get<StatusAilments>(a);
        const auto it = std::ranges::find_if(m_committed_commands, [a](const auto& p) { return p.first == a; });
        inputs.push_back(RoundCombatantInput{
            .entity = a,
            .is_ally = true,
            .alive = v != nullptr && v->Alive(),
            .status_mask = static_cast<u16>(st != nullptr ? st->mask : 0u),
            .level = r != nullptr ? r->level : 1,
            .agility = r != nullptr ? r->agility : 10,
            .command_kind = it != m_committed_commands.end() ? it->second.kind : ActionKind::Attack,
        });
    }
    for (const entt::entity e : m_enemies) {
        if (!reg.valid(e)) continue;
        const auto* v = reg.try_get<systems::Vitals>(e);
        const auto* r = reg.try_get<systems::ResolvedAttributes>(e);
        const auto* st = reg.try_get<StatusAilments>(e);
        inputs.push_back(RoundCombatantInput{
            .entity = e,
            .is_ally = false,
            .alive = v != nullptr && v->Alive(),
            .status_mask = static_cast<u16>(st != nullptr ? st->mask : 0u),
            .level = r != nullptr ? r->level : 1,
            .agility = r != nullptr ? r->agility : 10,
        });
    }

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

bool BattleScene::AnyAlive(const entt::registry& reg, Span<const entt::entity> team) const noexcept {
    for (const entt::entity e : team) {
        if (e == entt::null || !reg.valid(e)) continue;
        if (const auto* v = reg.try_get<systems::Vitals>(e); v != nullptr && v->Alive()) return true;
    }
    return false;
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

    // Dragon AP drain upkeep runs at start of transformed ally's turn.
    if (next->is_ally) (void)m_dragons.StepUpkeep(reg, actor, bus, rules);

    const auto it = std::ranges::find_if(m_committed_commands, [actor](const auto& p) { return p.first == actor; });
    CommandChoice choice = it != m_committed_commands.end() ? it->second : CommandChoice{.kind = ActionKind::Attack};
    if (choice.kind == ActionKind::Escape) ++m_escape_attempts;

    if (const auto* saved = reg.try_get<DragonSavedState>(actor); saved != nullptr && saved->active && saved->berserk) {
        std::vector<BerserkTargetCandidate> cands{};
        for (const auto& s : m_actor_slots) {
            const auto* v = reg.try_get<systems::Vitals>(s.entity);
            cands.push_back({s.entity, s.is_ally, v != nullptr && v->Alive()});
        }
        choice = {.kind = ActionKind::Attack, .target = DragonSystem::SelectBerserkTarget(cands, m_rng)};
    }

    if (choice.kind == ActionKind::Ability) {
        if (const SpellTimelineDef* tl = m_spells.Find(static_cast<u16>(choice.action_id))) {
            m_spell_playback.Start(*tl);
        }
    }

    const ActionOutcome outcome =
        m_resolver.ResolveAction(reg, m_content, actor, choice, m_allies, m_enemies, m_formation, m_escape_attempts,
                                 m_setup.scripted, m_setup.options, m_rng, bus, &m_damage_fx, rules);
    if (BattleActorSlot* s = FindActorSlot(actor)) s->attacking = true;
    if (choice.target != entt::null && outcome.hit) {
        if (BattleActorSlot* ts = FindActorSlot(choice.target)) ts->flash_timer = 0.25f;
    }
    if (outcome.escape.escaped) {
        m_status.escaped = true;
        m_status.finished = true;
        m_status.active = false;
        m_status.phase = RoundPhase::Finished;
        if (bus != nullptr) bus->Emit<BattleEnded>(BattleEnded{.escaped = true});
        return;
    }

    // Check boss phase transitions after enemy takes damage.
    for (usize i = 0u; i < m_enemies.size(); ++i) {
        if (!m_enemy_defs[i].boss) continue;
        const auto* v = reg.try_get<systems::Vitals>(m_enemies[i]);
        const auto* r = reg.try_get<systems::ResolvedAttributes>(m_enemies[i]);
        if (v == nullptr || r == nullptr || r->max_hp <= 0) continue;
        const f64 ratio = static_cast<f64>(v->hp) / static_cast<f64>(r->max_hp);
        const auto phase =
            m_boss_ai.UpdateBossPhase(m_enemies[i], m_enemy_defs[i].special_id, m_boss_phase_tier, ratio, bus);
        m_boss_phase_tier = phase.current_tier;
    }
    EvaluateOutcome(reg, bus, rules);
}

void BattleScene::AdvanceRoundEnd(entt::registry& reg, sim::EventBus* bus, const sim::RulePipelineRegistry* rules) {
    for (const BattleActorSlot& s : m_actor_slots) {
        if (const auto* st = reg.try_get<StatusAilments>(s.entity);
            st != nullptr && (st->mask & kBattleStatusPoisoned) != 0u) {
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
    if (!AnyAlive(reg, m_enemies)) {
        m_status.victory = true;
        m_status.finished = true;
        m_status.active = false;
        m_status.phase = RoundPhase::Finished;
        if (m_content != nullptr) {
            m_status.rewards = m_resolver.AwardVictory(reg, m_content->catalog, m_enemy_defs, m_allies, m_party_slugs,
                                                       m_setup.options, m_rng, bus, rules);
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

void BattleScene::UpdateVisualTimers(f32 dt_sec) noexcept {
    m_ring.Step(dt_sec);
    m_damage_fx.Advance(static_cast<f64>(dt_sec));
    m_camera_shake = std::max(0.0f, m_camera_shake - dt_sec * 1.8f);
    for (BattleActorSlot& slot : m_actor_slots) {
        slot.anim_time += dt_sec;
        slot.flash_timer = std::max(0.0f, slot.flash_timer - dt_sec * kFlashDecayRate);
        if (slot.attacking && slot.anim_time > 0.35f) slot.attacking = false;
    }
    if (m_spell_playback.Active()) {
        const SpellFrameCue cue = m_spell_playback.StepFrame();
        ApplySpellCameraCue(cue);
        if (cue.completed) {
            m_camera_distance = kDefaultBattleDistance;
            ++m_camera_cut_epoch;
        }
    }
}

void BattleScene::Step(entt::registry& reg, f64 dt_sec, sim::EventBus* bus, const sim::RulePipelineRegistry* rules) {
    if (!m_status.active) return;
    UpdateVisualTimers(static_cast<f32>(std::max(0.0, dt_sec)));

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

u64 BattleScene::TextureIdForSlot(const BattleActorSlot& slot) const noexcept {
    if (slot.is_ally) return kBattlePartyTexBaseId + static_cast<u64>(slot.anim_index);
    return kBattleEnemyTexBaseId + static_cast<u64>(slot.anim_index);
}

BattleRenderFrame BattleScene::BuildRenderFrame(const entt::registry& reg) const {
    BattleRenderFrame frame{};
    const f32 shake_x = m_camera_shake > 0.0f ? std::sin(m_camera_yaw_rad * 17.0f) * m_camera_shake * 0.25f : 0.0f;
    frame.camera = openbof::CameraView{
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

        const sim::RenderImage* sampled_image = nullptr;
        const bool has_clip =
            m_content != nullptr && (slot.is_ally ? (slot.anim_index < m_content->party_animations.size())
                                                  : (slot.anim_index < m_content->enemy_animations.size()));
        if (has_clip) {
            const BattleAnimation& anim = slot.is_ally ? m_content->party_animations[slot.anim_index]
                                                       : m_content->enemy_animations[slot.anim_index];
            sampled_image = slot.attacking ? anim.attack.SampleAt(slot.anim_time) : anim.idle.SampleAt(slot.anim_time);
        }
        if ((sampled_image == nullptr || sampled_image->width == 0u) && m_content != nullptr) {
            if (slot.is_ally && slot.anim_index < m_content->sprites.size() &&
                m_content->sprites[slot.anim_index].width > 0u) {
                sampled_image = &m_content->sprites[slot.anim_index];
            } else if (!slot.is_ally && slot.enemy_id < m_content->enemies.size() &&
                       m_content->enemies[slot.enemy_id].width > 0u) {
                sampled_image = &m_content->enemies[slot.enemy_id];
            }
        }

        const f32 depth = (slot.world_pos.x - m_camera_target.x) * cam_forward.x +
                          (slot.world_pos.z - m_camera_target.z) * cam_forward.z;
        const bool flashing = slot.flash_timer > 0.01f;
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
                    .color = flashing ? openbof::ColorRGBA{1.0f, 0.85f, 0.85f, 1.0f}
                                      : openbof::ColorRGBA{1.0f, 1.0f, 1.0f, 1.0f},
                    .texture_id = TextureIdForSlot(slot),
                    .brightmap_id = 0u,
                    .layer = 2u,
                    .blend = openbof::kBlendAlpha,
                    .world_space = true,
                    .mirror = !slot.is_ally,
                    .depth_test = true,
                    .depth_write = false,
                    .flash = flashing,
                },
            .image = sampled_image,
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
