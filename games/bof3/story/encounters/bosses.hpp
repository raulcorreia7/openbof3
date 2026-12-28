#pragma once

// [bof3:story.bosses] Unified boss encounter registry (35 encounters, BOSS001..BOSS055),
// multi-part/phase/hook runtime, and prologue Gary & Mogu encounter controller.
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
    u8 inserted_turn_slot = 0xFFu;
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

// Specialized encounter hooks.
void OnGaryMoguEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickNueRetreat(const BossEncounter& program, BossState& ctx);
void OnAmalgamEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler, u16 ability_id);
void TickAmalgam(const BossEncounter& program, BossState& ctx);
void TickBalioSunder(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideBalioSunderEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                         u8 script_var0);
void TickStallion(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideGarrContestEnding(const BossEncounter& program, BossState& ctx, u8 result_flags,
                                                         u8 script_var0);
void OnMikbaWeretigerEvent(const BossEncounter& program, BossState& ctx, BossEvent evt, u8 active_battler,
                           u16 ability_id);
void TickMikbaWeretiger(const BossEncounter& program, BossState& ctx);
[[nodiscard]] BossEndingDecision DecideMikbaWeretigerEnding(const BossEncounter& program, BossState& ctx,
                                                            u8 result_flags, u8 script_var0);
void TickMyriaFinal(const BossEncounter& program, BossState& ctx);

[[nodiscard]] f64 BossHpRatio(const BossEncounter& program, const BossState& ctx) noexcept;
void RegisterAllBosses(ProgramRegistry<BossEncounter>& registry);
void SeedBossPrototypes(const ProgramRegistry<BossEncounter>& registry, sim::PrototypeDb& out_db,
                        bof3::core::StableIdRegistry* ids = nullptr);
void HydrateFromCatalog(ProgramRegistry<BossEncounter>& registry, const sim::PrototypeDb& db,
                        const bof3::core::StableIdRegistry* ids = nullptr);

} // namespace bof3::story::boss
