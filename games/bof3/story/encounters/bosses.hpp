#pragma once

// [bof3:story.bosses] Unified boss encounter registry (35 encounters, BOSS001..BOSS055),
// multi-part/phase/hook runtime, and prologue Gary & Mogu encounter controller.

#include <bof3/assets/schema/types.hpp>
#include <bof3/story/encounters/spells.hpp>
#include <bof3/story/story_registry.hpp>
#include <bof3/systems/battle/boss_rules.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>

#include <array>

namespace bof3::story::boss {

using ::core::f64;
using ::core::i32;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;

inline constexpr usize kBossOverlayCount = 35u;
inline constexpr usize kMaxBossParts = 16u;

// Dauna Mine prologue (BOSS001) constants.
inline constexpr u16 kBoss001AbilityWhelpBreath = 0x51u;
inline constexpr u16 kBoss001WhelpBreathId = 0x51u;
inline constexpr u16 kBoss001CharSceneRecord = 0x5Fu;
inline constexpr u16 kBoss001CellGary = 99u;
inline constexpr u16 kBoss001CellFloor = 100u;
inline constexpr u16 kBoss001CharCellGary = 99u;
inline constexpr u16 kBoss001CharCellFloor = 100u;
inline constexpr u16 kBoss001CharPalette = 20u;
inline constexpr u16 kBoss001MoguCharTimer = 0x3Cu;
inline constexpr i32 kBoss001CoordHalf = 0x8000;
inline constexpr u8 kBoss001BattleResultCharredBit = 4u;
inline constexpr u8 kBoss001DefeatScenarioStep = 6u;
inline constexpr u8 kBoss001DefeatScenarioSubStep = 0x32u;

inline constexpr std::array<u8, 12> kBossGaryScripts = {0x19u, 0x99u, 0x1Au, 0x9Au, 0x1Bu, 0x9Bu,
                                                        0x1Au, 0x9Au, 0x19u, 0x99u, 0x00u, 0x00u};
inline constexpr std::array<u8, 12> kBossGaryCharredScripts = {0x01u, 0x81u, 0x01u, 0x81u, 0x01u, 0x81u,
                                                               0x01u, 0x81u, 0x01u, 0x81u, 0x00u, 0x00u};
inline constexpr std::array<u8, 12> kBossMoguScripts = {0x14u, 0x94u, 0x15u, 0x95u, 0x16u, 0x96u,
                                                        0x15u, 0x95u, 0x14u, 0x94u, 0x00u, 0x00u};
inline constexpr std::array<u8, 12> kBossMoguCharredScripts = {0x00u, 0x80u, 0x00u, 0x80u, 0x00u, 0x80u,
                                                               0x00u, 0x80u, 0x00u, 0x80u, 0x00u, 0x00u};

inline constexpr u32 kBoss012FlagBarrierActive = 1u << 0u;
inline constexpr u32 kBoss013FlagCaptureClamp = 1u << 0u;
inline constexpr u32 kBoss024FlagRegenUsed = 1u << 0u;
inline constexpr u32 kBoss055FlagSanctuary = 1u << 0u;
inline constexpr u32 kBoss055FlagStatusWave = 1u << 1u;
inline constexpr u32 kBoss055FlagHolocaust = 1u << 2u;
inline constexpr u32 kBoss055FlagDesperation = 1u << 3u;

// Mikba & Berserk Rei Weretiger encounter constants (BOSS034).
inline constexpr u16 kAbilityWeretiger = 0x58u;
inline constexpr u32 kBoss034FlagFirstTurnInserted = 1u << 0u;
inline constexpr u32 kBoss034FlagWeretigerGranted = 1u << 1u;
inline constexpr u16 kBoss034HumanFormSceneRecord = 0x1C1u;
inline constexpr i32 kBoss034SpinStartWidth = 190;
inline constexpr i32 kBoss034SpinStartHeight = 104;
inline constexpr i32 kBoss034SpinMinSize = 40;
inline constexpr u8 kBoss034SpinEndTimer = 64u;

enum class BossOverlayEvent : u8 {
    ActionStart = 0,
    RestartBegin,
    TurnEnd,
    Tick,
    EffectsLoaded,
    RestartEnd,
    BattleReset,
};

enum class BossEventMode : u8 {
    ActionStart = 0,
    RestartBegin = 1,
    TurnEnd = 2,
    Tick = 3,
    EffectsLoaded = 4,
    RestartEnd = 5,
    BattleReset = 6,
};

struct BossPartDesc {
    StrView name{};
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

struct BossOverlayContext {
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
    i32 spin_width = kBoss034SpinStartWidth;
    i32 spin_height = kBoss034SpinStartHeight;
    u8 part_count = 1u;
    std::array<BossPartState, kMaxBossParts> parts{};
    PsxPrimEmitter* prim_emitter = nullptr;
};

struct BossOverlayProgram {
    u32 boss_id = 0u;
    StrView name{};
    StrView display_name{};
    u8 part_count = 1u;
    std::array<BossPartDesc, kMaxBossParts> parts{};
    bool has_retreat_hp = false;
    bool has_weretiger_hook = false;
    bool has_floor_charring = false;
    bool has_spin_defeat = false;
    bool emits_overlay_prims = false;
    u16 restore_scene_record = 0u;
    void (*on_init)(const BossOverlayProgram& program, BossOverlayContext& ctx) = nullptr;
    void (*on_event)(const BossOverlayProgram& program, BossOverlayContext& ctx, BossOverlayEvent evt,
                     u8 active_battler, u16 ability_id) = nullptr;
    void (*on_tick)(const BossOverlayProgram& program, BossOverlayContext& ctx) = nullptr;
    BossEndingDecision (*on_ending)(const BossOverlayProgram& program, BossOverlayContext& ctx, u8 result_flags,
                                    u8 script_var0) = nullptr;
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
    static void OnBattleEvent(GaryMoguEncounterState& state, BossEventMode mode, u8 active_battler, u16 ability_id,
                              bool reprisal_pending, u8 target_selector) noexcept;
    static void StepGaryCollapse(GaryMoguEncounterState& state, i32 sampled_height,
                                 spells::PsxPrimEmitter* emitter = nullptr);
    static void StepMoguCollapse(GaryMoguEncounterState& state, i32 sampled_height) noexcept;
    [[nodiscard]] static GaryMoguEndingResult ChooseBattleEnding(const GaryMoguEncounterState& state, u8 current_step,
                                                                 u8 current_sub_step, bool defeat) noexcept;
    static void EndBattleRestoreCharredActors(GaryMoguEncounterState& state) noexcept;
};

using Boss001EncounterState = GaryMoguEncounterState;
using Boss001Overlay = GaryMoguBoss;

// Shared boss lifecycle helpers and specialized hooks.
void BossSharedInit(const BossOverlayProgram& program, BossOverlayContext& ctx);
void BossSharedOnEvent(const BossOverlayProgram& program, BossOverlayContext& ctx, BossOverlayEvent evt,
                       u8 active_battler, u16 ability_id);
void BossSharedOnTick(const BossOverlayProgram& program, BossOverlayContext& ctx);
[[nodiscard]] BossEndingDecision BossSharedOnEnding(const BossOverlayProgram& program, BossOverlayContext& ctx,
                                                    u8 result_flags, u8 script_var0);

void Boss001OnEvent(const BossOverlayProgram& program, BossOverlayContext& ctx, BossOverlayEvent evt, u8 active_battler,
                    u16 ability_id);
void Boss002OnTick(const BossOverlayProgram& program, BossOverlayContext& ctx);
void Boss012OnEvent(const BossOverlayProgram& program, BossOverlayContext& ctx, BossOverlayEvent evt, u8 active_battler,
                    u16 ability_id);
void Boss012OnTick(const BossOverlayProgram& program, BossOverlayContext& ctx);
void Boss013OnTick(const BossOverlayProgram& program, BossOverlayContext& ctx);
[[nodiscard]] BossEndingDecision Boss013OnEnding(const BossOverlayProgram& program, BossOverlayContext& ctx,
                                                 u8 result_flags, u8 script_var0);
void Boss024OnTick(const BossOverlayProgram& program, BossOverlayContext& ctx);
[[nodiscard]] BossEndingDecision Boss031OnEnding(const BossOverlayProgram& program, BossOverlayContext& ctx,
                                                 u8 result_flags, u8 script_var0);
void Boss034OnEvent(const BossOverlayProgram& program, BossOverlayContext& ctx, BossOverlayEvent evt, u8 active_battler,
                    u16 ability_id);
void Boss034OnTick(const BossOverlayProgram& program, BossOverlayContext& ctx);
[[nodiscard]] BossEndingDecision Boss034OnEnding(const BossOverlayProgram& program, BossOverlayContext& ctx,
                                                 u8 result_flags, u8 script_var0);
void Boss055OnTick(const BossOverlayProgram& program, BossOverlayContext& ctx);

[[nodiscard]] f64 BossComputeHpRatio(const BossOverlayProgram& program, const BossOverlayContext& ctx) noexcept;
void RegisterAllBossPrograms(ProgramRegistry<BossOverlayProgram>& registry);

} // namespace bof3::story::boss
