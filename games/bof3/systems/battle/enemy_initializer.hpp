#pragma once

#include <bof3/assets/schema/types.hpp>

namespace bof3::domain::battle::enemy_initializer {

inline constexpr u8 kActorFlagInUse = 0x01u;
inline constexpr u8 kSpecialBossFlags = 0x21u;
inline constexpr u16 kSpecialSceneIdA = 717u;
inline constexpr u16 kSpecialSceneIdB = 737u;
inline constexpr u8 kDefaultEnemyLayer = 4u;
inline constexpr u8 kEnemySlotBase = 3u;
inline constexpr u8 kScriptRecordUnset = 0xFFu;

struct EnemySlotState {
    u8 flags{};
    u8 mode{};
    u8 step{};
    u8 sub_step{};
    u8 pick{};
    u8 unk_06{};
    u8 fade_slot{};
    u8 facing{};
    u8 slot{};
    u8 draw_layer{};
    u8 active_flags{};
    u8 rotation{};
    u8 scale_flag{};
    u8 script_record{};
    u8 tint_flags{};
    u8 tint_r{};
    u8 tint_g{};
    u8 tint_b{};
    i32 vx{};
    i32 vy{};
    i32 vz{};
    i32 gravity{};
    i32 arg0{};
    i32 arg1{};
    i16 depth{};
    i16 screen_x{};
    i16 screen_y{};
    i32 pos_x{};
    i32 pos_y{};
    i32 pos_z_int{};
    u16 scene_id{};
    u8 identified{};
};

struct EncounterInfo {
    u16 scene_id{};
    u8 enemy_type{};
};

struct Host {
    void* user{};
    void (*arm_self)(void* user, u8 enemy_slot){};
    EncounterInfo (*encounter_info)(void* user, u16 enemy_index){};
    u8 (*scroll_dir)(void* user){};
    i16 (*sample_height)(void* user, i32 x, i32 y){};
    void (*select_scene_record)(void* user, u16 scene_id){};
    void (*load_enemy_battler)(void* user, u8 enemy_slot, u16 enemy_index){};
    void (*set_panel_offset)(void* user, u8 enemy_slot, u16 enemy_index){};
    u8 (*is_enemy_defeated)(void* user, u8 enemy_type){};
    void (*write_slot)(void* user, u8 enemy_slot, const EnemySlotState& state){};
    void (*set_identified)(void* user, u8 enemy_slot, u8 identified){};
    void (*increment_enemy_count)(void* user){};
};

inline void InitEnemy(Host& h, u8 enemy_slot, u16 enemy_index, i32 x, i32 y) noexcept {
    h.arm_self(h.user, enemy_slot);
    const EncounterInfo info = h.encounter_info(h.user, enemy_index);
    const bool special = info.scene_id == kSpecialSceneIdA || info.scene_id == kSpecialSceneIdB;

    EnemySlotState s{};
    s.flags = special ? kSpecialBossFlags : kActorFlagInUse;
    s.draw_layer = kDefaultEnemyLayer;
    s.slot = static_cast<u8>(enemy_slot + kEnemySlotBase);
    s.facing = static_cast<u8>(h.scroll_dir(h.user) ^ 2u);
    s.script_record = kScriptRecordUnset;
    s.pos_x = x;
    s.pos_y = y;
    s.pos_z_int = h.sample_height(h.user, x, y);
    s.scene_id = info.scene_id;

    h.write_slot(h.user, enemy_slot, s);
    h.select_scene_record(h.user, info.scene_id);
    h.load_enemy_battler(h.user, enemy_slot, enemy_index);
    h.set_panel_offset(h.user, enemy_slot, enemy_index);
    h.set_identified(h.user, enemy_slot, h.is_enemy_defeated(h.user, info.enemy_type));
    h.increment_enemy_count(h.user);
}

} // namespace bof3::domain::battle::enemy_initializer
