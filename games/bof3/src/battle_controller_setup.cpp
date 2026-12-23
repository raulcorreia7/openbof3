#include <bof3/systems/enemy_scaling.hpp>
#include <bof3/systems/post_battle_recovery.hpp>
#include <bof3/systems/stats.hpp>

#include "battle_controller.hpp"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <vector>

namespace bof3 {
namespace {

constexpr u32 kBattleFadeOutFrames = 8u;
constexpr u32 kBattleFadeInFrames = 10u;
constexpr i64 kEnemyBaseHp = 18;
constexpr i64 kEnemyBaseAp = 6;
constexpr i64 kEnemyBasePower = 7;
constexpr i64 kEnemyBaseDefense = 4;
constexpr i64 kEnemyBaseAgility = 6;
constexpr i64 kEnemyBaseInt = 4;
constexpr i64 kBossHpMultiplier = 3;
constexpr i64 kBaseExpReward = 24;
constexpr i64 kBaseZennyReward = 35;
constexpr f64 kBossPhaseTwoRatio = 0.5;
constexpr f64 kBossEnragedRatio = 0.25;
constexpr core::StrID kBossPhaseTwoEvent{"boss.phase_two"};
constexpr core::StrID kBossEnragedEvent{"boss.enraged"};

constexpr usize kEncounterSpawnOffsetCount = 49u;
constexpr usize kEncounterEnemyOffsetCount = 36u;
constexpr u32 kMaxRetailFormationEnemies = 8u;
constexpr u32 kScrollDirMask = 0x3u;
constexpr i32 kEncounterOriginOffsetHalfX = 10;
constexpr i32 kEncounterBreathingHalfTiles = 1;

struct HalfOffset {
    i16 x = 0;
    i16 y = 0;
};

// Retail bof3-decomp s_EncounterSpawnOffsets[49] (half-tile search spiral, sentinel omitted).
constexpr std::array<HalfOffset, kEncounterSpawnOffsetCount> kEncounterSpawnOffsets{{
    {0, 0},   {-1, -1}, {0, -1}, {1, -1}, {1, 0},   {1, 1},   {0, 1},   {-1, 1},  {-1, 0},  {-2, -2},
    {-1, -2}, {0, -2},  {1, -2}, {2, -2}, {2, -1},  {2, 0},   {2, 1},   {2, 2},   {1, 2},   {0, 2},
    {-1, 2},  {-2, 2},  {-2, 1}, {-2, 0}, {-2, -1}, {-3, -3}, {-2, -3}, {-1, -3}, {0, -3},  {1, -3},
    {2, -3},  {3, -3},  {3, -2}, {3, -1}, {3, 0},   {3, 1},   {3, 2},   {3, 3},   {2, 3},   {1, 3},
    {0, 3},   {-1, 3},  {-2, 3}, {-3, 3}, {-3, 2},  {-3, 1},  {-3, 0},  {-3, -1}, {-3, -2},
}};

// Retail bof3-decomp s_EncounterEnemyOffsets[36] encoded in exact half-tile units.
constexpr std::array<HalfOffset, kEncounterEnemyOffsetCount> kEncounterEnemyOffsets{{
    {6, 0},  {4, 3}, {4, -3}, {6, 0},  {2, 6}, {2, -6}, {8, 3}, {8, -3}, {2, 6},  {2, -6}, {2, 0},  {2, 6},
    {2, -6}, {8, 3}, {8, -3}, {2, 0},  {2, 8}, {2, -8}, {8, 0}, {8, 6},  {8, -6}, {1, 3},  {1, -3}, {1, 9},
    {1, -9}, {7, 0}, {7, 6},  {7, -6}, {1, 3}, {1, -3}, {1, 9}, {1, -9}, {7, 3},  {7, -3}, {7, 9},  {7, -9},
}};

void RotateRetailScrollDir(i32& x, i32& y, u8 scroll_dir) noexcept {
    u32 dir = static_cast<u32>(scroll_dir) & kScrollDirMask;
    while (dir != 0u) {
        const i32 prev_x = x;
        x = y;
        y = -prev_x;
        dir = (dir + 1u) & kScrollDirMask;
    }
}

[[nodiscard]] bool SpotClearWithPadding(Span<const EnemySpawnPlacement> placed, i32 cand_x, i32 cand_y, u8 reach,
                                        i32 extra_half_tiles) noexcept {
    const EnemySpawnPlacement candidate{.half_x = cand_x, .half_y = cand_y, .reach = reach};
    return std::ranges::all_of(placed, [&](const EnemySpawnPlacement& other) {
        return BattleController::ArePlacementsClear(candidate, other, extra_half_tiles);
    });
}

[[nodiscard]] Opt<EnemySpawnPlacement> SearchPass(Span<const EnemySpawnPlacement> placed, i32 base_x, i32 base_y,
                                                  u8 reach, i32 extra_half_tiles, bool fallback_pass) noexcept {
    for (const HalfOffset& step : kEncounterSpawnOffsets) {
        const i32 cx = base_x + step.x;
        const i32 cy = base_y + step.y;
        if (SpotClearWithPadding(placed, cx, cy, reach, extra_half_tiles)) {
            return EnemySpawnPlacement{.half_x = cx, .half_y = cy, .reach = reach, .used_fallback_pass = fallback_pass};
        }
    }
    return std::nullopt;
}

} // namespace

void BattleController::SetPlacementConfig(EncounterPlacementConfig cfg) {
    m_placement_cfg = std::move(cfg);
}

bool BattleController::ArePlacementsClear(const EnemySpawnPlacement& a, const EnemySpawnPlacement& b,
                                          i32 extra_half_tiles) noexcept {
    const i32 combined = static_cast<i32>(a.reach) + 1 + static_cast<i32>(b.reach) + 1 + extra_half_tiles;
    return std::abs(a.half_x - b.half_x) >= combined || std::abs(a.half_y - b.half_y) >= combined;
}

Opt<EnemySpawnPlacement> BattleController::FindEncounterEnemySlot(Span<const EnemySpawnPlacement> placed,
                                                                  u32 total_enemies, u32 placed_index, u8 reach,
                                                                  i32 origin_half_x, i32 origin_half_y,
                                                                  u8 scroll_dir) noexcept {
    if (total_enemies == 0u) return std::nullopt;
    const u32 table_count = std::min(total_enemies, kMaxRetailFormationEnemies);
    const u32 row_base = (table_count * (table_count - 1u)) / 2u;
    const usize slot_idx = std::min<usize>(static_cast<usize>(row_base + std::min(placed_index, table_count - 1u)),
                                           kEncounterEnemyOffsets.size() - 1u);
    const HalfOffset off = kEncounterEnemyOffsets[slot_idx];
    i32 x = static_cast<i32>(off.x) + kEncounterOriginOffsetHalfX;
    i32 y = static_cast<i32>(off.y);
    RotateRetailScrollDir(x, y, scroll_dir);
    const i32 base_x = origin_half_x + x;
    const i32 base_y = origin_half_y + y;

    if (const auto pass1 = SearchPass(placed, base_x, base_y, reach, kEncounterBreathingHalfTiles, false)) {
        return pass1;
    }
    return SearchPass(placed, base_x, base_y, reach, 0, true);
}

void BattleController::CleanupEnemies(entt::registry& reg) {
    auto enemies = reg.view<systems::IsEnemy>();
    reg.destroy(enemies.begin(), enemies.end());
}

void BattleController::BeginTransition(const BattleRequest& request, FadeState& fade) {
    m_request = request;
    if (m_request.enemy_count == 0u) m_request.enemy_count = 1u;
    m_transition_ticks = request.transition_ticks;
    m_phase = BattlePhase::Transition;
    fade.Start(FadeKind::WhiteOut, kBattleFadeOutFrames);
}

void BattleController::ConfigureRulesAndDirector(BattleContextArgs& args) {
    auto& reg = args.world.Registry();
    auto& bctx = reg.ctx().contains<systems::BattleContext>() ? reg.ctx().get<systems::BattleContext>()
                                                              : reg.ctx().emplace<systems::BattleContext>();
    if (args.features.use_modern_battle_rules) {
        bctx.SetRules(std::make_unique<systems::ModernRules>());
    } else {
        bctx.SetRules(std::make_unique<systems::VanillaRules>());
    }
    bctx.event_bus = &args.world.EventsBus();
    bctx.turn_history.clear();
    bctx.round_index = 0u;

    if (args.features.enable_ai_director) {
        m_ai_director = std::make_unique<BattleAiDirector>();
        DirectorPacingInput pacing{};
        pacing.party_avg_level = static_cast<i32>(std::max<i64>(1, m_request.enemy_level));
        m_ai_director->Configure(pacing);
    } else {
        m_ai_director.reset();
    }
}

void BattleController::SpawnEnemies(BattleContextArgs& args) {
    auto& reg = args.world.Registry();
    CleanupEnemies(reg);
    m_skipped_spawn_count = 0u;
    const u32 base_count = std::max(1u, m_request.enemy_count);
    const u32 count = (args.features.enable_enemy_scaling && args.session.scaling_config.enabled)
                          ? systems::ComputeUnboundedPackCount(
                                base_count, 1, std::max<i64>(1, m_request.enemy_level), args.session.scaling_config,
                                static_cast<i32>(m_request.encounter_id), m_encounter_tier)
                          : base_count;
    std::vector<EnemySpawnPlacement> placed{};
    placed.reserve(count);

    for (u32 i = 0u; i < count; ++i) {
        const u8 reach =
            i < m_placement_cfg.enemy_reaches.size() ? m_placement_cfg.enemy_reaches[i] : m_placement_cfg.default_reach;
        const auto slot = FindEncounterEnemySlot(Span<const EnemySpawnPlacement>(placed.data(), placed.size()), count,
                                                 static_cast<u32>(placed.size()), reach, m_placement_cfg.origin_half_x,
                                                 m_placement_cfg.origin_half_y, m_placement_cfg.scroll_dir);
        if (!slot.has_value()) {
            ++m_skipped_spawn_count;
            continue;
        }
        placed.push_back(*slot);

        const entt::entity enemy = reg.create();
        const bool is_boss = m_request.is_boss && i == 0u;
        systems::BaseAttributes base{};
        base.level = std::max<i64>(1, m_request.enemy_level);
        base.max_hp = is_boss ? kEnemyBaseHp * kBossHpMultiplier : kEnemyBaseHp;
        base.max_ap = kEnemyBaseAp;
        base.power = kEnemyBasePower;
        base.defense = kEnemyBaseDefense;
        base.agility = kEnemyBaseAgility;
        base.intelligence = kEnemyBaseInt;
        reg.emplace<systems::BaseAttributes>(enemy, base);
        reg.emplace<systems::Vitals>(enemy,
                                     systems::Vitals{base.max_hp, base.max_ap, 0.0, systems::kDefaultAtbThreshold});
        reg.emplace<systems::IsEnemy>(enemy);
        reg.emplace<EnemySpawnPlacement>(enemy, *slot);
        if (args.features.enable_enemy_scaling && args.session.scaling_config.enabled) {
            systems::ApplyUnboundedEnemyScaling(reg, enemy, base.level, args.session.scaling_config, m_encounter_tier);
        }
        if (is_boss) {
            systems::BossPhaseGraph graph{};
            graph.thresholds.push_back({systems::BossPhase::PhaseTwo, kBossPhaseTwoRatio, kBossPhaseTwoEvent, {}});
            graph.thresholds.push_back({systems::BossPhase::Enraged, kBossEnragedRatio, kBossEnragedEvent, {}});
            (void)graph.machine.TransitionTo(systems::BossPhase::PhaseOne);
            reg.emplace<systems::BossPhaseGraph>(enemy, std::move(graph));
            (void)BossRules::EnemySpec(m_request.boss_ai_id);
        }
        if (m_ai_director != nullptr) {
            EnemyCombatantDesc desc{.entity = enemy,
                                    .role = is_boss ? EnemyAiRole::Boss : EnemyAiRole::Melee,
                                    .is_boss = is_boss,
                                    .boss_ai_id = m_request.boss_ai_id};
            if (is_boss) {
                (void)m_ai_director->RegisterBoss(desc);
            } else {
                (void)m_ai_director->RegisterEnemy(desc);
            }
        }
    }
    (void)systems::ResolveDirtyStats(reg);
}

void BattleController::EnterBattle(BattleContextArgs& args) {
    EndEnemyTurnTicket();
    m_damage_fx.Clear();
    m_phase = BattlePhase::Active;
    m_selected_cmd = BattleMenuCommand::Attack;
    m_turns_executed = 0u;
    m_escape_attempts = 0u;
    m_examine_attempts = 0u;
    m_tickets_acquired = 0u;
    m_tickets_released = 0u;
    m_last_damage_amount = 0;
    m_last_examine_learned = false;
    m_last_core_blocked = false;
    m_last_spell_crit = false;
    m_defending = false;
    m_crit_visual = {};
    m_crit_cue_count = 0u;
    m_encounter_tier =
        systems::ClassifyEnemyEncounterTier(static_cast<i32>(m_request.encounter_id), 0u, m_request.is_boss);
    SetSpellCritSeed(kDefaultSpellCritSeed ^ static_cast<u64>(m_request.encounter_id));
    args.session.last_battle_encounter_id = m_request.encounter_id;
    args.session.last_boss_ai_id = m_request.boss_ai_id;

    ConfigureRulesAndDirector(args);
    SpawnEnemies(args);
    args.fade.Start(FadeKind::BlackIn, kBattleFadeInFrames);
}

void BattleController::EnterVictory(BattleContextArgs& args) {
    EndEnemyTurnTicket();
    m_phase = BattlePhase::Victory;
    const i64 level = std::max<i64>(1, m_request.enemy_level);
    const i64 count = static_cast<i64>(std::max(1u, m_request.enemy_count));
    systems::RewardScaleRequest exp_req{.value = kBaseExpReward * count,
                                        .kind = systems::RewardKind::Exp,
                                        .base_level = 1,
                                        .effective_level = level,
                                        .is_boss = m_request.is_boss,
                                        .enabled = args.features.enable_enemy_scaling,
                                        .tier = m_encounter_tier,
                                        .enemy_pack_scaling = args.session.scaling_config.enemy_pack_scaling,
                                        .encounter_id = static_cast<i32>(m_request.encounter_id)};
    systems::RewardScaleRequest zenny_req = exp_req;
    zenny_req.value = kBaseZennyReward * count;
    zenny_req.kind = systems::RewardKind::Zenny;
    m_reward_exp = systems::ScaleReward(exp_req);
    m_reward_zenny = systems::ScaleReward(zenny_req);

    args.session.inventory.currency += m_reward_zenny;
    args.session.total_exp_earned += m_reward_exp;
    args.session.total_zenny_earned += m_reward_zenny;
    ++args.session.encounters_won;
    args.session.last_battle_outcome = systems::BattleOutcome::Victory;

    if (args.features.enable_post_battle_recovery) {
        m_recovered_count = systems::ApplyPostBattleRecovery(
            args.world.Registry(), args.session.roster, args.features.recovery_mode, args.session.last_battle_outcome);
    } else {
        m_recovered_count = 0u;
    }
    if (m_request.is_boss) {
        (void)BossRules::EvaluateEnding(m_request.encounter_id, BossRules::kBattleResultVictory, 0u);
    }
    CleanupEnemies(args.world.Registry());
    m_ai_director.reset();
}

} // namespace bof3
