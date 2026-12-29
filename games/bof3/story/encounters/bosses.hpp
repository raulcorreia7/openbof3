#pragma once

// [bof3:story.bosses] Unified boss encounter registry (35 encounters, BOSS001..BOSS055),
// multi-part/phase/hook state machines, and prologue Gary & Mogu encounter controller.
// Source: bof3-decomp src/overlays/boss/boss001/13/ .. boss055/16/, src/overlays/boss/shared/

#include <bof3/assets/schema/types.hpp>
#include <bof3/story/encounters/spells.hpp>
#include <bof3/story/registry.hpp>
#include <bof3/systems/battle/boss_rules.hpp>
#include <bof3/systems/core/catalog_view.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>

#include <array>
#include <utility>

namespace bof3::story::boss {

using ::core::f64;
using ::core::i32;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;

inline constexpr usize kBossCount = 35u;
inline constexpr usize kMaxBossParts = 16u;
inline constexpr u16 kNoSoundId = 0xFFFFu;
inline constexpr u8 kNoTurnSlot = 0xFFu;
inline constexpr u8 kDefaultNinaEscapeTurns = 8u;

// Dauna Mine prologue (Gary & Mogu) tuning.
struct GaryMoguConfig {
    u16 whelp_breath_ability = 0x51u;
    u16 charred_scene_record = 0x5Fu;
    u16 gary_cell = 99u;
    u16 floor_cell = 100u;
    u16 charred_palette = 20u;
    u16 mogu_char_timer = 0x3Cu;
    i32 coord_half = 0x8000;
    u8 battle_result_charred_bit = 4u;
    u8 defeat_scenario_step = 6u;
    u8 defeat_scenario_sub_step = 0x32u;

    std::array<u8, 12> gary_scripts = {0x19u, 0x99u, 0x1Au, 0x9Au, 0x1Bu, 0x9Bu,
                                       0x1Au, 0x9Au, 0x19u, 0x99u, 0x00u, 0x00u};
    std::array<u8, 12> gary_charred_scripts = {0x01u, 0x81u, 0x01u, 0x81u, 0x01u, 0x81u,
                                               0x01u, 0x81u, 0x01u, 0x81u, 0x00u, 0x00u};
    std::array<u8, 12> mogu_scripts = {0x14u, 0x94u, 0x15u, 0x95u, 0x16u, 0x96u,
                                       0x15u, 0x95u, 0x14u, 0x94u, 0x00u, 0x00u};
    std::array<u8, 12> mogu_charred_scripts = {0x00u, 0x80u, 0x00u, 0x80u, 0x00u, 0x80u,
                                               0x00u, 0x80u, 0x00u, 0x80u, 0x00u, 0x00u};
};

inline constexpr GaryMoguConfig kGaryMogu{};

// Mikba & Berserk Rei Weretiger encounter tuning.
struct MikbaWeretigerConfig {
    u16 weretiger_ability = 0x58u;
    u16 human_form_scene_record = 0x1C1u;
    i32 spin_start_width = 190;
    i32 spin_start_height = 104;
    i32 spin_min_size = 40;
    u8 spin_end_timer = 64u;
};

inline constexpr MikbaWeretigerConfig kMikbaWeretiger{};

enum class BossEvent : u8 {
    ActionStart = 0,
    RestartBegin = 1,
    TurnEnd = 2,
    Tick = 3,
    EffectsLoaded = 4,
    RestartEnd = 5,
    BattleReset = 6,
};

enum class BossFlag : u32 {
    None = 0u,
    GaryMoguCharred = 1u << 0u,
    AmalgamBarrier = 1u << 0u,
    BalioCaptureClamp = 1u << 0u,
    StallionRegenUsed = 1u << 0u,
    MikbaFirstTurnInserted = 1u << 0u,
    MikbaWeretigerGranted = 1u << 1u,
    MikbaDefeatSpinActive = 1u << 2u,
    MyriaSanctuary = 1u << 0u,
    MyriaStatusWave = 1u << 1u,
    MyriaHolocaust = 1u << 2u,
    MyriaDesperation = 1u << 3u,

    // Encounter-specific state machine flags (bits 4..15).
    ReprisalArmed = 1u << 4u,
    CollapseComplete = 1u << 5u,
    RetreatArmed = 1u << 4u,
    RetreatFleeing = 1u << 5u,
    DissolveActive = 1u << 4u,
    AmalgamWipeActive = 1u << 4u,
    NinaFreed = 1u << 4u,
    BalioSpokeFreed = 1u << 5u,
    SunderSpokeFreed = 1u << 6u,
    HorsemanLowHp = 1u << 7u,
    SunderSpokeRetreat = 1u << 8u,
    BalioRetreating = 1u << 9u,
    NinaRevealed = 1u << 10u,
    LeftDodaiCollapsed = 1u << 4u,
    RightDodaiCollapsed = 1u << 5u,
    ArenaSilenceActive = 1u << 4u,
    EntranceDone = 1u << 4u,
    DuelBeydKo = 1u << 4u,
    DuelZigKo = 1u << 5u,
    DuelPlayerInterfered = 1u << 6u,
    ZigTauntPending = 1u << 7u,
    ZigTaunting = 1u << 8u,
    DropActive = 1u << 4u,
    GisshanExposed = 1u << 4u,
    DiveActive = 1u << 4u,
    GaistCoreDefeated = 1u << 4u,
    LungeActive = 1u << 4u,
    AmmoniteAltForm = 1u << 4u,
    CameraCentered = 1u << 5u,
    BarrageActive = 1u << 4u,
    MikbaSpinFlashPlayed = 1u << 4u,
};

[[nodiscard]] constexpr BossFlag operator|(BossFlag a, BossFlag b) noexcept {
    return static_cast<BossFlag>(std::to_underlying(a) | std::to_underlying(b));
}

struct BossPartDesc {
    Str name{};
    u16 scene_record = 0u;
    u8 script_id = 0u;
    bool targetable = true;
    bool overlay_layer = false;
};

struct BossPartState {
    i32 hp = 100;
    i32 max_hp = 100;
    u16 scene_record = 0u;
    u8 script_id = 0u;
    bool alive = true;
    bool mirror = false;
};

struct BossState {
    u32 boss_id = 0u;
    u32 tick = 0u;
    u32 boss_flags = 0u;
    u8 battle_result = 0u;
    u8 phase_tier = 1u;
    u8 defeat_sub_step = 0u;
    u8 active_battler = 0u;
    u8 rei_party_slot = 1u;
    bool rei_low_hp = false;
    bool reload_party = false;
    bool inserted_first_turn = false;
    u8 inserted_turn_slot = kNoTurnSlot;
    bool forced_ability = false;
    u16 forced_ability_id = 0u;
    bool weretiger_granted = false;
    bool retreat_triggered = false;
    bool allow_signature = false;
    bool escalate_aoe = false;
    u16 spin_angle = 0u;
    u8 spin_timer = 1u;
    i32 spin_width = kMikbaWeretiger.spin_start_width;
    i32 spin_height = kMikbaWeretiger.spin_start_height;
    u8 part_count = 1u;
    std::array<BossPartState, kMaxBossParts> parts{};
    PsxPrimEmitter* prim_emitter = nullptr;

    // Extended instance-scoped state machine fields for all 35 boss overlays.
    u8 encounter_variant = 0u;
    u8 mode_step = 0u;
    u8 sub_step = 0u;
    u8 work_index = 0u;
    u16 work_timer = 0u;
    u16 flash_threshold = 0u;
    u16 active_dialogue_id = 0u;
    u16 last_sound_id = kNoSoundId;
    u16 target_selector = 0u;
    u16 silence_mask = 0u;
    u8 round = 1u;
    u8 turn_cursor = 0u;
    u8 nina_escape_turns = kDefaultNinaEscapeTurns;
    u8 bounce_count = 0u;
    u8 ring_radius = 0u;
    u8 wipe_progress = 0u;
    u8 dodai_right_tile = 0u;
    u8 dodai_left_tile = 0u;
    i32 effect_pos_x = 0;
    i32 effect_pos_z = 0;
    i32 effect_vel_z = 0;
    i32 effect_accel_z = 0;
    i32 saved_boss_hp = 0;
    i32 saved_boss_ap = 0;
    i32 saved_right_dodai_hp = 0;
    i32 saved_left_dodai_hp = 0;
    i32 training_damage_dealt = 0;
    i32 training_damage_taken = 0;
    u16 training_defend_hits = 0u;
    bool reprisal_pending = false;
    bool event_pending = false;
    bool ryu_dragon_form = false;
    bool operator_damage_nulled = false;
    bool palette_anim_active = false;
    bool cast_overlay_active = false;

    [[nodiscard]] constexpr bool HasFlag(BossFlag flag) const noexcept {
        return (boss_flags & std::to_underlying(flag)) != 0u;
    }
    constexpr void SetFlag(BossFlag flag) noexcept { boss_flags |= std::to_underlying(flag); }
    constexpr void ClearFlag(BossFlag flag) noexcept { boss_flags &= ~std::to_underlying(flag); }
    constexpr void ToggleFlag(BossFlag flag) noexcept { boss_flags ^= std::to_underlying(flag); }
};

struct BossEncounter;

// Default boss lifecycle hooks (used as default member initializers on BossEncounter).
void InitBoss(const BossEncounter& program, BossState& ctx);
void OnBossEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickBoss(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideBossEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                  u8 script_var0);

struct BossEncounter {
    u32 boss_id = 0u;
    Str name{};
    Str display_name{};
    u8 part_count = 1u;
    std::array<BossPartDesc, kMaxBossParts> parts{};
    bool has_retreat_hp = false;
    bool has_weretiger_hook = false;
    bool has_floor_charring = false;
    bool has_spin_defeat = false;
    bool emits_overlay_prims = false;
    u16 restore_scene_record = 0u;
    ::core::StrID script_hook_id{};
    void* userdata = nullptr;
    void (*on_init)(const BossEncounter& program, BossState& ctx) = InitBoss;
    void (*on_event)(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler,
                     u16 ability_id) = OnBossEvent;
    void (*on_tick)(const BossEncounter& program, BossState& ctx) = TickBoss;
    BossEndingDecision (*on_ending)(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                    u8 script_var0) = DecideBossEnding;
};

struct GaryMoguActorState {
    u8 collapse_step = 0u;
    i32 pos_y_fixed = 0;
    i32 pos_z_int = 0;
    u16 scene_record = 0u;
    u8 script_id = 0u;
    bool mirror = true;
    bool charred = false;
    bool visible_in_area = false;
    std::array<u8, 12> active_scripts{};
};

struct GaryMoguEncounterState {
    u16 work_timer = 0u;
    u32 boss_flags = 0u;
    u8 battle_result = 0u;
    bool ryu_dragon_form = false;
    bool force_whelp_breath = false;
    i32 gary_hp = 100;
    i32 gary_max_hp = 100;
    i32 mogu_hp = 100;
    i32 mogu_max_hp = 100;
    GaryMoguActorState gary{};
    GaryMoguActorState mogu{};
};

struct GaryMoguEndingResult {
    u8 scenario_step = 0u;
    u8 scenario_sub_step = 0u;
    bool end_to_area = true;
};

class GaryMoguBoss {
public:
    static void Reset(GaryMoguEncounterState& state) noexcept;
    static void OnBattleEvent(GaryMoguEncounterState& state, BossEvent evt, u8 active_battler, u16 ability_id,
                              bool reprisal_pending, u8 target_selector) noexcept;
    static void StepGaryCollapse(GaryMoguEncounterState& state, i32 sampled_height,
                                 spells::PsxPrimEmitter* emitter = nullptr);
    static void StepMoguCollapse(GaryMoguEncounterState& state, i32 sampled_height) noexcept;
    [[nodiscard]] static GaryMoguEndingResult ChooseBattleEnding(const GaryMoguEncounterState& state, u8 current_step,
                                                                 u8 current_sub_step, bool defeat) noexcept;
    static void EndBattleRestoreCharredActors(GaryMoguEncounterState& state) noexcept;
};

// Childhood / Early encounter hooks (BOSS001..BOSS028, implemented in boss_handlers.cpp).
void InitGaryMogu(const BossEncounter& program, BossState& ctx);
void OnGaryMoguEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickGaryMogu(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideGaryMoguEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                      u8 script_var0);

void OnNueEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickNueRetreat(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideNueEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                 u8 script_var0);

void InitMineCrew(const BossEncounter& program, BossState& ctx);
void OnMineCrewEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickMineCrew(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideMineCrewEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                      u8 script_var0);

void InitOperator(const BossEncounter& program, BossState& ctx);
void OnOperatorEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickOperator(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideOperatorEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                      u8 script_var0);

void OnArenaChallengerEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler,
                            u16 ability_id);
void TickArenaChallenger(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideArenaChallengerEnding(const BossEncounter& program, BossState& ctx,
                                                             u8 result_flags, u8 script_var0);

void InitAmalgam(const BossEncounter& program, BossState& ctx);
void OnAmalgamEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickAmalgam(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideAmalgamEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                     u8 script_var0);

void InitBalioSunder(const BossEncounter& program, BossState& ctx);
void OnBalioSunderEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickBalioSunder(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideBalioSunderEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                         u8 script_var0);

void OnRockyEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickRocky(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideRockyEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                   u8 script_var0);

void OnPoochEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickPooch(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecidePoochEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                   u8 script_var0);

void OnMutantEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickMutant(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideMutantEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                    u8 script_var0);

void InitContestDodai(const BossEncounter& program, BossState& ctx);
void OnContestDodaiEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler,
                         u16 ability_id);
void TickContestDodai(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideContestDodaiEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                          u8 script_var0);

void OnContestEmitaiEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler,
                          u16 ability_id);
void TickContestEmitai(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideContestEmitaiEnding(const BossEncounter& program, BossState& ctx,
                                                           u8 result_flags, u8 script_var0);

void InitContestGarr(const BossEncounter& program, BossState& ctx);
void OnContestGarrEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickContestGarr(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideContestGarrEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                         u8 script_var0);

void InitBullyTrio(const BossEncounter& program, BossState& ctx);
void OnBullyTrioEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickBullyTrio(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideBullyTrioEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                       u8 script_var0);

void OnStallionEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickStallion(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideStallionEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                      u8 script_var0);

void InitBeydZigDuel(const BossEncounter& program, BossState& ctx);
void OnBeydZigDuelEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickBeydZigDuel(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideBeydZigDuelEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                         u8 script_var0);

void OnGarrArenaEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickGarrArena(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideGarrArenaEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                       u8 script_var0);

// Adult / Late encounter hooks (BOSS029..BOSS055, implemented in boss_handlers_adult.cpp).
void OnDolphinEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickDolphin(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideDolphinEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                     u8 script_var0);

void OnGisshanEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickGisshan(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideGisshanEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                     u8 script_var0);

void OnGarrShrineEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickGarrShrine(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideGarrContestEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                         u8 script_var0);

void OnDragonZombieEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler,
                         u16 ability_id);
void TickDragonZombie(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideDragonZombieEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                          u8 script_var0);

void OnGuardianEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickGuardian(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideGuardianEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                      u8 script_var0);

void OnMikbaWeretigerEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler,
                           u16 ability_id);
void TickMikbaWeretiger(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideMikbaWeretigerEnding(const BossEncounter& program, BossState& ctx,
                                                            u8 result_flags, u8 script_var0);

void OnGaistEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickGaist(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideGaistEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                   u8 script_var0);

void OnAnglerEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickAngler(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideAnglerEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                    u8 script_var0);

void OnElderEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickElder(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideElderEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                   u8 script_var0);

void InitAmmonite(const BossEncounter& program, BossState& ctx);
void OnAmmoniteEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickAmmonite(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideAmmoniteEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                      u8 script_var0);

void OnHugeSlugEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickHugeSlug(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideHugeSlugEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                      u8 script_var0);

void OnSampleFourEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickSampleFour(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideSampleFourEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                        u8 script_var0);

void OnManmoEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickManmo(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideManmoEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                   u8 script_var0);

void OnArchmageEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickArchmage(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideArchmageEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                      u8 script_var0);

void OnChimeraEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickChimera(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideChimeraEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                     u8 script_var0);

void OnTeepoEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickTeepo(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideTeepoEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                   u8 script_var0);

void OnDragonLordEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickDragonLord(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideDragonLordEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                        u8 script_var0);

void InitMyriaFinal(const BossEncounter& program, BossState& ctx);
void OnMyriaFinalEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickMyriaFinal(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideMyriaFinalEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                        u8 script_var0);

[[nodiscard]] f64 BossHpRatio(const BossEncounter& program, const BossState& ctx) noexcept;
void RegisterAllBosses(ProgramRegistry<BossEncounter>& registry);
void SeedBossPrototypes(const ProgramRegistry<BossEncounter>& registry, sim::PrototypeDb& out_db,
                        bof3::core::StableIdRegistry* ids = nullptr);
void HydrateFromCatalog(ProgramRegistry<BossEncounter>& registry, const sim::PrototypeDb& db,
                        const bof3::core::StableIdRegistry* ids = nullptr);

} // namespace bof3::story::boss
