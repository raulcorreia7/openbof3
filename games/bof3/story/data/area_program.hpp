#pragma once

// [bof3:area.program] Clean-room area program interface and camera rail types (AREA000..AREA200).
#include <bof3/assets/schema/types.hpp>
#include <bof3/story/data/program_registry.hpp>
#include <bof3/systems/core/psx_prim_emitter.hpp>

#include <vector>

namespace bof3::story {

using ::core::i16;
using ::core::i32;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;
inline constexpr u32 kAct1AreaMinId = 0u;
inline constexpr u32 kAct1AreaMaxId = 35u;
inline constexpr usize kAct1AreaCount = 36u;

enum class AreaFeatureFlags : u32 {
    None = 0u,
    Interior = 1u << 0u,
    Dungeon = 1u << 1u,
    Village = 1u << 2u,
    HasCameraRails = 1u << 3u,
    HasFishing = 1u << 4u,
    HasWallTrail = 1u << 5u,
    HasCellPaletteFx = 1u << 6u,
    HasWorldReload = 1u << 7u,
};

struct AreaCameraRail {
    i32 min_x = 0;
    i32 max_x = 0;
    i32 min_y = 0;
    i32 max_y = 0;
    i16 target_pitch = -682;
    i16 target_yaw = 512;
};

struct AreaScriptContext {
    u32 area_id = 0u;
    u32 frame_count = 0u;
    i32 player_cell_x = 0;
    i32 player_cell_y = 0;
    u8 script_index = 0u;
    u8 result_facing = 0xFFu;
    bool camera_locked = false;
    i16 camera_pitch = -682;
    i16 camera_yaw = 512;
    PsxPrimEmitter* prim_emitter = nullptr;
    std::vector<u32> triggered_events{};
};

struct AreaProgram {
    u32 area_id = 0u;
    StrView name{};
    StrView display_name{};
    u32 features = 0u;
    AreaCameraRail default_rail{};
    void (*on_enter)(AreaScriptContext& ctx) = nullptr;
    void (*on_tick)(AreaScriptContext& ctx) = nullptr;
    u8 (*on_area_script)(AreaScriptContext& ctx, u8 script_index) = nullptr;
};

// Shared area overlay helpers (deduplicated across area000..035).
void AreaSharedApplyCameraRail(AreaScriptContext& ctx, const AreaCameraRail& rail) noexcept;
void AreaSharedTriggerCellPalette(AreaScriptContext& ctx, u16 cell_x, u16 cell_y, u16 palette_id);
void AreaSharedEmitWallTrail(AreaScriptContext& ctx, i32 cell_x, i32 cell_y);
[[nodiscard]] u8 AreaSharedDefaultScript(AreaScriptContext& ctx, u8 script_index);

// Registers all 36 Act 1 area handlers (area000..area035) in ProgramRegistry<AreaProgram>.
void RegisterAct1AreaPrograms(ProgramRegistry<AreaProgram>& registry);

} // namespace bof3::story
