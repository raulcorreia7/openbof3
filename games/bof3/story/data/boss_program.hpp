#pragma once

// [bof3:boss.program] Clean-room boss encounter program registry (35 encounters, BOSS001..BOSS055)
// and shared multi-part/phase/hook runtime.
// Includes multi-part boss bodies (Nue, Balio & Sunder, Stallion, Garr, Mikba, Elder,
// Dragon Lord, Chimera, Teepo, Myria) and boss034 Berserk Rei Weretiger hook.

#include <bof3/assets/schema/types.hpp>
#include <bof3/story/data/program_registry.hpp>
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

// Dauna Mine prologue floor charring constants (cells (99, 20) and (100, 20)).
inline constexpr u16 kBoss001CellGary = 99u;
inline constexpr u16 kBoss001CellFloor = 100u;
#ifndef BOF3_BOSS001_CHAR_PALETTE_DECLARED
  #define BOF3_BOSS001_CHAR_PALETTE_DECLARED
inline constexpr u16 kBoss001CharPalette = 20u;
#endif
inline constexpr u16 kBoss001WhelpBreathId = 0x51u;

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

// Shared deduplicated boss overlay lifecycle helpers.
void BossSharedInit(const BossOverlayProgram& program, BossOverlayContext& ctx);
void BossSharedOnEvent(const BossOverlayProgram& program, BossOverlayContext& ctx, BossOverlayEvent evt,
                       u8 active_battler, u16 ability_id);
void BossSharedOnTick(const BossOverlayProgram& program, BossOverlayContext& ctx);
[[nodiscard]] BossEndingDecision BossSharedOnEnding(const BossOverlayProgram& program, BossOverlayContext& ctx,
                                                    u8 result_flags, u8 script_var0);

// Specialized retail boss hooks (boss001 floor charring, boss002 Nue retreat/claws,
// boss012 Amalgam barrier, boss013 Balio & Sunder clamp/capture, boss024 Stallion regen,
// boss031 Garr duel, boss034 Mikba + Berserk Rei Weretiger, boss055 Myria 4-tier phases).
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

// Utility to compute total HP ratio across all targetable parts of a boss.
[[nodiscard]] f64 BossComputeHpRatio(const BossOverlayProgram& program, const BossOverlayContext& ctx) noexcept;

// Registers all 35 retail boss overlays (boss001..boss055) in ProgramRegistry.
void RegisterAllBossPrograms(ProgramRegistry<BossOverlayProgram>& registry);

} // namespace bof3::story::boss
