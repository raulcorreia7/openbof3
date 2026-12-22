#pragma once

#include <bof3/domain/world/field_layout.hpp>

#include <span>

namespace bof3::domain::world {

using TestFlagFn = i32 (*)(const u8*, i32);
using FindZoneFn = const u8* (*)(i16, i16, u16);

inline constexpr usize kGameAreaReqAreaIdOffset = 0x10u;
inline constexpr usize kGameAreaReqXOffset = 0x14u;
inline constexpr usize kGameAreaReqCellXOffset = 0x16u;
inline constexpr usize kGameAreaReqYOffset = 0x18u;
inline constexpr usize kGameAreaReqCellYOffset = 0x1Au;
inline constexpr usize kGameAreaReqFacingOffset = 0x1Cu;
inline constexpr usize kGameAreaReqTypeOffset = 0x1Du;
inline constexpr usize kGameAreaPrevSelectionOffset = 0x1Fu;

inline constexpr usize kAreaLoadExitsOffset = 0x40u;
inline constexpr usize kAreaLoadExitListsOffset = 0x48u;
inline constexpr usize kAreaLoadExitCountsOffset = 0x50u;
inline constexpr usize kAreaLoadLastExitOffset = 0x60u;
inline constexpr usize kSaveSceneFlagRowsOffset = 0x5B0u;
inline constexpr usize kLocaleStride = 0x0Cu;
inline constexpr usize kLocaleChoiceStride = 0x0Au;
inline constexpr usize kMusicChoiceStride = 0x10u;
inline constexpr usize kScratchByte1Offset = 0x01u;
inline constexpr usize kSceneFlagRowBytes = 8u;
inline constexpr u8 kWorldMapRequestType = 11u;
inline constexpr u16 kLighthouseAreaID = 0x4Cu;

struct CellHookEntry {
    u16 area_id{};
    PairI32Fn fn{};
};

struct LinkRequestContext {
    u8* game = nullptr;
    u8* game_area = nullptr;
    u8* scratchpad = nullptr;
    const u8* save_data = nullptr;
    const u8* area_load = nullptr;
    std::span<const u16> world_map_area_ids{};
    const u8* music_choices = nullptr;
    TestFlagFn test_flag = nullptr;
    FindZoneFn find_zone = nullptr;
};

[[nodiscard]] inline i8 run_cell_hook(i32 entry_x, i32 entry_y, u16 area_id, PairI32Fn test_return_point,
                                      ZeroI8Fn lighthouse_hook, std::span<const CellHookEntry> entries) {
    if ((test_return_point(entry_x, entry_y) & 0xFF) != 0) {
        return 1;
    }
    if (area_id == kLighthouseAreaID) {
        return lighthouse_hook();
    }
    for (const CellHookEntry& entry : entries) {
        if (entry.area_id == area_id) {
            return entry.fn(entry_x, entry_y);
        }
    }
    return 0;
}

inline void pick_entry_request_type(u8* game_area, std::span<const u16> world_map_area_ids) noexcept {
    const auto area_id = read_at<u16>(game_area, kGameAreaReqAreaIdOffset);
    for (const u16 candidate : world_map_area_ids) {
        if (area_id == candidate) {
            write_at<u8>(game_area, kGameAreaReqTypeOffset, kWorldMapRequestType);
            return;
        }
    }
    write_at<u8>(game_area, kGameAreaReqTypeOffset, kUIModeFadeIn);
}

inline void select_entry_music(i16 x, i16 y, u16 area_id, const u8* game, u8* game_area, const u8* save_data,
                               const u8* music_choices, FindZoneFn find_zone, TestFlagFn test_flag) {
    u8 result = 0u;
    if ((read_at<u16>(game, kGameFlagsOffset) & 0x80u) != 0u) {
        result = read_at<u8>(save_data, kSaveBgmIdOffset);
    } else {
        const u8* zone = find_zone(x, y, area_id);
        if (zone[7] == 0u) {
            result = zone[6];
        } else {
            const u8* choice = music_choices + static_cast<usize>(zone[6]) * kMusicChoiceStride;
            const i32 limit = choice[8];
            const u8* entry = read_at<const u8*>(choice, 0x00u);
            const u8* table = save_data + kSaveSceneFlagRowsOffset;
            for (i32 done = 0; done < limit; ++done, entry += 3) {
                if (test_flag(table + static_cast<usize>(entry[1]) * kSceneFlagRowBytes, entry[2]) != 0) {
                    break;
                }
            }
            result = entry[0];
        }
    }
    write_at<u8>(game_area, kGameAreaPrevSelectionOffset, result);
}

[[nodiscard]] inline bool is_link_matching_cell(const u8* link, i32 cell_x, i32 cell_y) noexcept {
    const u8 cx = link[0];
    const u8 cy = link[1];
    const u8 mode = link[8];
    for (i32 i = static_cast<i32>(link[9]) - 1; i >= 0; --i) {
        const bool hit = mode != 0u ? ((cell_x & 0xFF) == cx && (cell_y & 0xFF) == cy + i)
                                    : ((cell_x & 0xFF) == cx + i && (cell_y & 0xFF) == cy);
        if (hit) {
            return true;
        }
    }
    return false;
}

inline void apply_link_destination(const u8* link, const LinkRequestContext& ctx) {
    const auto key = read_at<u16>(link, 2u);
    if (key == 0xFFFFu) {
        const auto idx = read_at<u16>(link, 4u);
        const auto* lists = read_at<const u8* const*>(ctx.area_load, kAreaLoadExitListsOffset);
        const auto* counts = read_at<const u8*>(ctx.area_load, kAreaLoadExitCountsOffset);
        const u8* choice = lists[idx];
        const i32 count = counts[idx];
        const u8* flag_rows = ctx.save_data + kSaveSceneFlagRowsOffset;
        for (i32 n = 0; n < count; ++n, choice += kLocaleChoiceStride) {
            if (ctx.test_flag(flag_rows + static_cast<usize>(choice[6]) * kSceneFlagRowBytes, choice[7]) != 0) {
                break;
            }
        }
        write_at<u16>(ctx.game_area, kGameAreaReqAreaIdOffset, read_at<u16>(choice, 0u));
        write_at<u32>(ctx.game_area, kGameAreaReqXOffset,
                      (static_cast<u32>(read_at<u16>(choice, 2u)) << 8) & 0xFF8000u);
        write_at<u32>(ctx.game_area, kGameAreaReqYOffset,
                      (static_cast<u32>(read_at<u16>(choice, 4u)) << 8) & 0xFF8000u);
        write_at<u8>(ctx.game_area, kGameAreaReqFacingOffset, choice[8]);
    } else {
        write_at<u16>(ctx.game_area, kGameAreaReqAreaIdOffset, key);
        write_at<u32>(ctx.game_area, kGameAreaReqXOffset, (static_cast<u32>(read_at<u16>(link, 4u)) << 8) & 0xFF8000u);
        write_at<u32>(ctx.game_area, kGameAreaReqYOffset, (static_cast<u32>(read_at<u16>(link, 6u)) << 8) & 0xFF8000u);
        write_at<u8>(ctx.game_area, kGameAreaReqFacingOffset, link[10]);
    }
    const auto facing = read_at<u8>(ctx.game_area, kGameAreaReqFacingOffset);
    write_at<u8>(ctx.scratchpad, kScratchByte1Offset, static_cast<u8>((facing >> 4) & 0x07u));
    write_at<u8>(ctx.game_area, kGameAreaReqFacingOffset, static_cast<u8>(facing & 0x8Fu));
    pick_entry_request_type(ctx.game_area, ctx.world_map_area_ids);
    select_entry_music(read_at<i16>(ctx.game_area, kGameAreaReqCellXOffset),
                       read_at<i16>(ctx.game_area, kGameAreaReqCellYOffset),
                       read_at<u16>(ctx.game_area, kGameAreaReqAreaIdOffset), ctx.game, ctx.game_area, ctx.save_data,
                       ctx.music_choices, ctx.find_zone, ctx.test_flag);
}

[[nodiscard]] inline i32 request_link_at_cell(i32 cell_x, i32 cell_y, const LinkRequestContext& ctx) {
    const auto* exits = read_at<const u8*>(ctx.area_load, kAreaLoadExitsOffset);
    const i8 last_exit = read_at<i8>(ctx.area_load, kAreaLoadLastExitOffset);
    for (i8 n = last_exit; n >= 0; --n) {
        const u8* link = exits + static_cast<usize>(n) * kLocaleStride;
        if (is_link_matching_cell(link, cell_x, cell_y)) {
            apply_link_destination(link, ctx);
            return 0;
        }
    }
    return 1;
}

} // namespace bof3::domain::world
