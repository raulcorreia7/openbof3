#pragma once

#include <engine/core/scalars.hpp>

#include <array>

namespace bof3::assets::formats {

using ::core::u32;
using ::core::usize;
struct PaletteArena {
    u32 begin, last_start, end;
};

inline constexpr usize kRetailModuleCount = 8;
inline constexpr usize kRetailSpriteEntryCount = 5;

struct EntryAddresses {
    u32 game;
    std::array<u32, kRetailModuleCount> modules;
    u32 sprite_magic; // Shared by raw sprites and magic scripts.
    std::array<u32, kRetailSpriteEntryCount> sprites;
    u32 auxiliary, resources, messages, encounters;
    u32 battle_script, magic_script, area_script, actors, cells, map;
    PaletteArena palettes;
};

inline constexpr EntryAddresses kUsaAddresses{
    .game = 0x80195800,
    .modules = {0x80096800, 0x800c1800, 0x800f5000, 0x801ce400, 0x801d0c00, 0x801eec00, 0x801f2c00, 0x801f6c00},
    .sprite_magic = 0x8003b800,
    .sprites = {0x8003b80c, 0x8005680c, 0x8005f80c, 0x8007180c, 0x8007a80c},
    .auxiliary = 0x80117000,
    .resources = 0x8001a000,
    .messages = 0x80010000,
    .encounters = 0x800e4000,
    .battle_script = 0x800f0800,
    .magic_script = 0x800c3800,
    .area_script = 0x800d3800,
    .actors = 0x800e3800,
    .cells = 0x80032000,
    .map = 0x80104000,
    .palettes = {0x80033800, 0x80036e00, 0x80037800},
};

} // namespace bof3::assets::formats
