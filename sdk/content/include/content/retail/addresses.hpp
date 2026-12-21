#pragma once

#include <array>
#include <cstdint>

namespace content::retail {

struct PaletteArena {
    std::uint32_t begin, last_start, end;
};

struct EntryAddresses {
    std::uint32_t game;
    std::array<std::uint32_t, 8> modules;
    std::uint32_t sprite_magic; // Shared by raw sprites and magic scripts.
    std::array<std::uint32_t, 5> sprites;
    std::uint32_t auxiliary, resources, messages, encounters;
    std::uint32_t battle_script, magic_script, area_script, actors, cells, map;
    PaletteArena palettes;
};

inline constexpr EntryAddresses usa_addresses{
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

} // namespace content::retail
