#pragma once

#include <bof3/systems/save/ps1_save_data.hpp>
#include <engine/core/math.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <array>
#include <vector>

namespace bof3::save {

using ::core::u8;
using ::core::u16;
using ::core::u32;
using ::core::u64;
using ::core::i8;
using ::core::i32;
using ::core::i64;
using ::core::f32;
using ::core::byte;
using ::core::ByteSpan;
using ::core::Str;
using ::core::Expected;
using core::StrView;

inline constexpr u32 kWorldSnapshotMagic = 0x5357424Fu; // "OBWS"
inline constexpr u32 kWorldSnapshotVersion = 2u;

enum class SnapshotError : u8 {
    None = 0,
    InvalidMagic,
    UnsupportedVersion,
    Truncated,
    ChecksumMismatch,
    Malformed,
};

struct SnapshotPlayClock {
    u8 hours = 0u;
    u8 minutes = 0u;
    u8 seconds = 0u;
    u8 thirtieths = 0u;
    bool operator==(const SnapshotPlayClock&) const noexcept = default;
};

struct SnapshotGameRand {
    u32 retail_seed = 1u;   // Canonical PS1 LCG: seed = seed * 0x41C64E6D + 0x3039
    u64 sideband_seed = 0u; // Widescreen/visual sideband stream
    u8 rng_mode = 0u;       // 0 = Retail/Classic
    bool operator==(const SnapshotGameRand&) const noexcept = default;
};

struct SnapshotFlagBank {
    std::array<std::array<u8, 8>, 20> scenario_rows{};
    std::array<u8, 40> event_flags{};
    std::array<u8, 32> chest_flags{};
    std::array<u8, 32> search_spot_flags{};
    std::array<u32, 8> encountered_enemies{};
    std::array<u32, 8> identified_enemies{};
    std::array<u32, 8> learned_abilities{};
    u32 found_genes = 0u;
    std::vector<u8> masters_met{};
    std::vector<u8> masters_apprenticed{};
    std::vector<u64> extended_flags{};
    bool operator==(const SnapshotFlagBank&) const noexcept = default;
};

struct SnapshotPartyMember {
    u32 character_id = 0u;
    Str name{};
    u8 age_stage = 0u;
    bool joined = false;
    bool active = false;
    bool is_leader = false;
    u32 level = 1u;
    u64 exp = 0u;
    i64 hp = 0;
    i64 max_hp = 1;
    i64 ap = 0;
    i64 max_ap = 1;
    i64 power = 0;
    i64 defense = 0;
    i64 agility = 0;
    i64 intelligence = 0;
    i64 willpower = 0;
    u32 status_mask = 0u;
    i32 fatigue = 0;
    u8 master_id = 0u;
    u8 master_level = 0u;
    std::vector<u16> equip_slots{}; // Weapon, Shield, Helm, Armor, Acc1, Acc2 (+ modded slots)
    std::vector<u16> learned_abilities{};
    std::vector<u16> learned_enemy_skills{};
    std::vector<u16> spliced_genes{};
    bool dragon_transformed = false;
    u16 dragon_form_id = 0u;
    bool operator==(const SnapshotPartyMember&) const noexcept = default;
};

struct SnapshotItemStack {
    u16 item_id = 0u;
    u8 category = 0u;
    i32 quantity = 0;
    bool operator==(const SnapshotItemStack&) const noexcept = default;
};

struct SnapshotInventory {
    i64 zenny = 0;
    std::vector<SnapshotItemStack> stacks{};
    std::vector<u16> vital_items{};
    std::vector<u16> ability_stock{};
    bool operator==(const SnapshotInventory&) const noexcept = default;
};

struct SnapshotFieldActor {
    u16 actor_id = 0u;
    i32 x_fixed = 0; // 16.16 fixed-point
    i32 y_fixed = 0;
    i32 z_fixed = 0;
    u8 facing = 0u;
    u8 anim_id = 0u;
    u8 state = 0u;
    bool visible = true;
    bool operator==(const SnapshotFieldActor&) const noexcept = default;
};

struct SnapshotFieldState {
    u16 area_id = 0u;
    Str area_slug{};
    i32 player_x_fixed = 0;
    i32 player_y_fixed = 0;
    i32 player_z_fixed = 0;
    u8 player_facing = 0u;
    f32 camera_yaw_deg = 0.0f;
    u16 camera_angle_12bit = 0u;
    u32 encounter_gauge = 0u;
    u32 step_counter = 0u;
    u16 return_area_id = 0u;
    i32 return_x_fixed = 0;
    i32 return_y_fixed = 0;
    u8 return_pending = 0u;
    std::vector<SnapshotFieldActor> actors{};
    bool operator==(const SnapshotFieldState&) const noexcept = default;
};

struct SnapshotBattleEnemy {
    u16 enemy_id = 0u;
    Str name{};
    i64 hp = 0;
    i64 max_hp = 1;
    i64 ap = 0;
    i64 max_ap = 0;
    u32 status_mask = 0u;
    u8 ai_phase = 0u;
    bool alive = true;
    bool operator==(const SnapshotBattleEnemy&) const noexcept = default;
};

struct SnapshotBattleState {
    bool in_battle = false;
    u16 encounter_id = 0u;
    u32 turn_number = 0u;
    u8 phase = 0u;
    u8 active_actor_index = 0u;
    u8 command_cursor = 0u;
    u8 target_cursor = 0u;
    u64 pending_exp = 0u;
    u64 pending_zenny = 0u;
    std::vector<u16> pending_drops{};
    std::vector<u8> turn_queue{};
    std::vector<SnapshotBattleEnemy> enemies{};
    bool operator==(const SnapshotBattleState&) const noexcept = default;
};

struct SnapshotScriptVmState {
    u16 scenario_id = 0u;
    u8 scene_step = 0u;
    u8 scene_substep = 0u;
    u16 scene_event_timer = 0u;
    std::array<i32, 4> script_vars{};
    u32 vm_pc = 0u;
    u32 vm_wait_ticks = 0u;
    std::vector<u32> vm_call_stack{};
    u32 active_dialogue_id = 0u;
    u32 active_dialogue_cursor = 0u;
    bool operator==(const SnapshotScriptVmState&) const noexcept = default;
};

struct SnapshotProgression {
    u32 chapter = 0u;
    u32 battle_count = 0u;
    u32 total_zenny_earned = 0u;
    u32 chests_opened = 0u;
    u32 search_spots_found = 0u;
    u32 fishing_sessions = 0u;
    u8 fishing_rank = 0u;
    u8 master_battle_streak = 0u;
    i8 fairy_count = 0;
    u8 fairy_culture = 0u;
    u8 fairy_job_progress = 0u;
    RetailDesertCrossing desert{};
    bool operator==(const SnapshotProgression&) const noexcept = default;
};

struct SnapshotConfig {
    i8 message_speed = 1;
    u8 window_style = 0u;
    u8 window_clut = 0u;
    bool mono_sound = false;
    bool autorun = false;
    u8 controller_preset = 0u;
    bool widescreen = false;
    u8 ui_backend = 0u; // 0 = retail, 1 = rml
    bool operator==(const SnapshotConfig&) const noexcept = default;
};

// Complete hot-reload WorldSnapshot replacing the 7-field Game::Serialize stub.
struct WorldSnapshot {
    u8 game_mode = 0u;
    u8 return_mode = 0u;
    Str hero_name{"Ryu"};
    u64 tick_count = 0u;
    u64 save_count = 0u;
    SnapshotPlayClock play_clock{};
    SnapshotGameRand rng{};
    SnapshotConfig config{};
    SnapshotFlagBank flags{};
    SnapshotProgression progression{};
    std::vector<SnapshotPartyMember> party{};
    SnapshotInventory inventory{};
    SnapshotFieldState field{};
    SnapshotBattleState battle{};
    SnapshotScriptVmState vm{};
    bool operator==(const WorldSnapshot&) const noexcept = default;
};

[[nodiscard]] std::vector<byte> SerializeWorldSnapshot(const WorldSnapshot& snap);
[[nodiscard]] Expected<WorldSnapshot, SnapshotError> DeserializeWorldSnapshot(ByteSpan bytes);

} // namespace bof3::save
