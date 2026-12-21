#pragma once

#include "bench_support.hpp"

#include <algorithm>
#include <array>
#include <span>
#include <utility>
#include <vector>

namespace bof3::video::bench {

// Synthetic scenes use the same command packets as the game.
inline constexpr usize kMaxPacketWords = 12;
inline constexpr u32 kRectOpaque = 0x60u;
inline constexpr u32 kRectSemi = 0x62u;
inline constexpr u32 kTileEight = kRectOpaque | 0x04u | (2u << 3u);
inline constexpr u32 kTileSixteen = kRectOpaque | 0x04u | (3u << 3u);
inline constexpr u32 kQuadTextured = 0x2Cu;
inline constexpr u32 kQuadTexturedSemi = 0x2Eu;
inline constexpr u32 kQuadShaded = 0x38u;
inline constexpr u32 kLineOpaque = 0x40u;
inline constexpr i32 kTileSize = 16;
inline constexpr i32 kTileColumns = kScreen.w / kTileSize;
inline constexpr i32 kGlyphSize = 8;

enum class Blend : u8 {
    Opaque,
    Semi,
};

enum class TileSide : u8 {
    Eight,
    Sixteen,
};

struct Command {
    std::array<Word, kMaxPacketWords> words{};
    u32 count{};
};

struct DrawGroup {
    u16 page{};
    std::vector<Command> commands;
};

using SceneProgram = std::vector<DrawGroup>;

template <usize N> inline void emit(std::vector<Command>& commands, const std::array<Word, N>& words) {
    static_assert(N <= kMaxPacketWords);
    Command command{};
    command.count = static_cast<u32>(N);
    std::copy(words.begin(), words.end(), command.words.begin());
    commands.push_back(command);
}

inline void emit_flat_rect(std::vector<Command>& commands, Region area, u32 color, Blend blend) {
    const u32 opcode = blend == Blend::Semi ? kRectSemi : kRectOpaque;
    emit(commands, std::array<Word, 3>{(opcode << 24u) | color, xy_word(area.x, area.y), wh_word(area.w, area.h)});
}

inline void emit_textured_tile(std::vector<Command>& commands, i32 x, i32 y, TileSide side, u32 u, u32 v, u32 tint,
                               u32 clut) {
    const u32 opcode = side == TileSide::Sixteen ? kTileSixteen : kTileEight;
    emit(commands, std::array<Word, 3>{(opcode << 24u) | tint, xy_word(x, y), uv_word(u, v, clut)});
}

inline void emit_textured_quad(std::vector<Command>& commands, Region area, u32 u, u32 v, u32 tint, Blend blend,
                               u16 page) {
    const u32 opcode = blend == Blend::Semi ? kQuadTexturedSemi : kQuadTextured;
    const u32 uw = static_cast<u32>(area.w);
    const u32 vh = static_cast<u32>(area.h);
    emit(commands, std::array<Word, 9>{(opcode << 24u) | tint, xy_word(area.x, area.y), uv_word(u, v),
                                       xy_word(area.x + area.w, area.y), uv_word(u + uw, v, page),
                                       xy_word(area.x + area.w, area.y + area.h), uv_word(u + uw, v + vh),
                                       xy_word(area.x, area.y + area.h), uv_word(u, v + vh)});
}

inline void emit_shaded_quad(std::vector<Command>& commands, Region area, u32 top, u32 bottom) {
    emit(commands, std::array<Word, 8>{(kQuadShaded << 24u) | top, xy_word(area.x, area.y), top,
                                       xy_word(area.x + area.w, area.y), bottom, xy_word(area.x, area.y + area.h),
                                       bottom, xy_word(area.x + area.w, area.y + area.h)});
}

inline void emit_line(std::vector<Command>& commands, i32 x0, i32 y0, i32 x1, i32 y1, u32 color) {
    emit(commands, std::array<Word, 3>{(kLineOpaque << 24u) | color, xy_word(x0, y0), xy_word(x1, y1)});
}

inline void append_tile_grid(std::vector<Command>& commands, i32 top, i32 rows, u32 salt) {
    for (i32 ty = 0; ty < rows; ++ty) {
        for (i32 tx = 0; tx < kTileColumns; ++tx) {
            const u32 id = (static_cast<u32>(tx) * 13u + static_cast<u32>(ty) * 7u + salt) & 255u;
            const u32 u = (id & 15u) * static_cast<u32>(kTileSize);
            const u32 v = ((id >> 4u) & 15u) * static_cast<u32>(kTileSize);
            emit_textured_tile(commands, tx * kTileSize, top + ty * kTileSize, TileSide::Sixteen, u, v, kNeutralTint,
                               0u);
        }
    }
}

inline void append_glyphs(std::vector<Command>& commands, i32 left, i32 top, i32 columns, i32 count, u32 salt,
                          u32 color) {
    for (i32 i = 0; i < count; ++i) {
        const u32 glyph = (static_cast<u32>(i) * 7u + salt) & 255u;
        const u32 u = (glyph & 15u) * static_cast<u32>(kGlyphSize);
        const u32 v = ((glyph >> 4u) & 15u) * static_cast<u32>(kGlyphSize);
        emit_textured_tile(commands, left + (i % columns) * 10, top + (i / columns) * 12, TileSide::Eight, u, v, color,
                           kGlyphClut);
    }
}

inline void append_window(std::vector<Command>& commands, Region area, u32 fill, u32 border) {
    emit_flat_rect(commands, area, fill, Blend::Semi);
    const i32 right = area.x + area.w - 1;
    const i32 bottom = area.y + area.h - 1;
    emit_line(commands, area.x, area.y, right, area.y, border);
    emit_line(commands, right, area.y, right, bottom, border);
    emit_line(commands, right, bottom, area.x, bottom, border);
    emit_line(commands, area.x, bottom, area.x, area.y, border);
}

inline SceneProgram build_field_scene() {
    SceneProgram program;
    program.reserve(3);

    DrawGroup backdrop{.page = kPagePlain, .commands = {}};
    backdrop.commands.reserve(326);
    append_tile_grid(backdrop.commands, 0, 15, 0u);
    constexpr std::array<u32, 4> tints{0xE0E0E0u, 0xC8DCFFu, 0xFFD2AAu, 0xBEF5C8u};
    for (i32 i = 0; i < 12; ++i) {
        const i32 x = 10 + (i % 4) * 76 + (i / 4) * 6;
        const i32 y = 28 + (i / 4) * 38;
        emit_flat_rect(backdrop.commands, Region{x + 4, y + 30, 24, 8}, color_word(16, 18, 28), Blend::Semi);
        emit_textured_quad(backdrop.commands, Region{x, y, 30, 34}, static_cast<u32>((i * 32) % 192),
                           static_cast<u32>((i * 16) % 160), tints[static_cast<usize>(i) & 3u],
                           i % 4 == 3 ? Blend::Semi : Blend::Opaque, kPagePlain);
    }
    program.push_back(std::move(backdrop));

    DrawGroup glow{.page = kPageAdd, .commands = {}};
    glow.commands.reserve(4);
    for (i32 i = 0; i < 4; ++i) {
        emit_textured_quad(glow.commands, Region{40 + i * 68, 36 + (i & 1) * 14, 22, 22},
                           static_cast<u32>((i * 40) % 200), 160u, color_word(255, 220, 140), Blend::Semi, kPageAdd);
    }
    program.push_back(std::move(glow));

    DrawGroup ui{.page = kPageGlyph, .commands = {}};
    ui.commands.reserve(32);
    append_window(ui.commands, Region{8, 176, 304, 56}, color_word(16, 24, 64), color_word(220, 230, 255));
    append_glyphs(ui.commands, 16, 184, 12, 24, 0u, color_word(240, 230, 180));
    program.push_back(std::move(ui));
    return program;
}

inline SceneProgram build_battle_scene() {
    SceneProgram program;
    program.reserve(3);

    DrawGroup field{.page = kPagePlain, .commands = {}};
    field.commands.reserve(176);
    emit_shaded_quad(field.commands, kScreen, color_word(20, 32, 72), color_word(96, 68, 44));
    append_tile_grid(field.commands, 112, 8, 0x3Bu);
    constexpr std::array<u32, 4> tints{0xF0D0C0u, 0xC8E0FFu, 0xE0FFC8u, 0xFFE0A0u};
    for (i32 i = 0; i < 8; ++i) {
        const i32 x = 16 + (i % 4) * 72 + (i / 4) * 10;
        const i32 y = 112 + (i / 4) * 18 + (i % 3) * 4;
        emit_textured_quad(field.commands, Region{x, y, 44, 44}, static_cast<u32>((i * 40) % 160),
                           static_cast<u32>((i * 24) % 160), tints[static_cast<usize>(i) & 3u],
                           i % 3 == 0 ? Blend::Semi : Blend::Opaque, kPagePlain);
    }
    for (i32 i = 0; i < 4; ++i) {
        emit_textured_quad(field.commands, Region{22 + i * 28, 190, 24, 34}, static_cast<u32>((i * 32) % 192), 24u,
                           color_word(232, 232, 232), Blend::Opaque, kPagePlain);
    }
    program.push_back(std::move(field));

    DrawGroup effects{.page = kPageAdd, .commands = {}};
    effects.commands.reserve(10);
    for (i32 i = 0; i < 6; ++i) {
        const i32 x = 18 + (i % 3) * 74;
        const i32 y = 120 + (i / 3) * 14 + (i % 2) * 6;
        emit_textured_quad(effects.commands, Region{x, y, 24, 24}, static_cast<u32>((i * 24) % 200), 192u,
                           color_word(255, 196, 120), Blend::Semi, kPageAdd);
    }
    for (i32 i = 0; i < 4; ++i) {
        emit_flat_rect(effects.commands, Region{36 + i * 68, 108 + (i & 1) * 10, 18, 6}, color_word(120, 80, 40),
                       Blend::Semi);
    }
    program.push_back(std::move(effects));

    DrawGroup ui{.page = kPageGlyph, .commands = {}};
    ui.commands.reserve(24);
    append_window(ui.commands, Region{168, 164, 144, 68}, color_word(12, 18, 44), color_word(220, 230, 255));
    append_glyphs(ui.commands, 176, 172, 8, 16, 5u, color_word(240, 230, 180));
    program.push_back(std::move(ui));
    return program;
}

inline DrawState scene_draw_state() {
    DrawState state{};
    state.left = 0;
    state.top = 0;
    state.right = kScreen.w - 1;
    state.bottom = kScreen.h - 1;
    state.page = kPagePlain;
    return state;
}

inline bool draw_program(Surface& surface, DrawState state, const SceneProgram& program) {
    bool consumed_all = true;
    for (const DrawGroup& group : program) {
        state.page = group.page;
        surface.configure(state);
        for (const Command& command : group.commands) {
            const std::span<const Word> words(command.words.data(), static_cast<usize>(command.count));
            const bool consumed = surface.draw(words) == words.size();
            consumed_all = consumed && consumed_all;
        }
    }
    return consumed_all;
}

inline bool upload_scene_pages(Surface& surface, std::span<const Byte> primary, std::span<const Byte> secondary,
                               std::span<const Byte> palette) {
    return surface.upload({512, 0, 256, 256}, primary) && surface.upload({512, 256, 256, 256}, secondary) &&
           surface.upload({0, 256, 256, 1}, palette);
}

inline bool load_scene_vram(Surface& surface, std::span<const Byte> primary, std::span<const Byte> secondary,
                            std::span<const Byte> palette) {
    surface.clear(kScreen, 8, 12, 20);
    return upload_scene_pages(surface, primary, secondary, palette);
}

inline Digest scene_checksum(std::span<const Byte> rgb555, std::span<const Byte> rgb24,
                             std::span<const Byte> native) noexcept {
    return combine(combine(checksum(rgb555), checksum(rgb24)), checksum(native));
}

inline void run_scene_workloads(Checks& checks) {
    constexpr i32 kSceneLoadIters = 12;
    constexpr i32 kSceneIters = 12;
    const auto primary = pattern(256, 256, 0u);
    const auto secondary = pattern(256, 256, 3u);
    const auto palette = pattern(256, 1, 5u);
    const std::span<const Byte> primary_span(primary);
    const std::span<const Byte> secondary_span(secondary);
    const std::span<const Byte> palette_span(palette);

    Surface loader;
    loader.reset();
    checks.expect(load_scene_vram(loader, primary_span, secondary_span, palette_span), "scene load");
    std::vector<Byte> load_probe(static_cast<usize>(256) * 256u * 2u);
    checks.expect(loader.read(kTextureArea, load_probe), "scene load read");
    const Digest load_sum = checksum(load_probe);
    const f64 load_total =
        measure(kSceneLoadIters, [&] { (void)load_scene_vram(loader, primary_span, secondary_span, palette_span); });
    report("synthetic scene load pages", kSceneLoadIters, load_total, load_sum);

    Surface scene;
    scene.reset();
    const DrawState frame_state = scene_draw_state();
    scene.configure(frame_state);
    checks.expect(upload_scene_pages(scene, primary_span, secondary_span, palette_span), "scene upload");

    std::vector<Byte> scene_rgb555(static_cast<usize>(kScreen.w) * static_cast<usize>(kScreen.h) * 4u);
    std::vector<Byte> scene_rgb24(scene_rgb555.size());
    std::vector<Byte> scene_native(static_cast<usize>(kScreen.w) * static_cast<usize>(kScreen.h) * 2u);
    const std::span<Byte> rgb555_span(scene_rgb555);
    const std::span<Byte> rgb24_span(scene_rgb24);
    const View view_555{.area = kScreen, .enabled = true};
    const View view_rgb24{.area = kScreen, .format = DisplayFormat::Rgb24, .enabled = true};
    const auto frame = [&](const SceneProgram& program) {
        scene.clear(kScreen, 8, 12, 20);
        const bool drawn = draw_program(scene, frame_state, program);
        const bool shown = scene.render(view_555, rgb555_span) && scene.render(view_rgb24, rgb24_span);
        return drawn && shown;
    };

    const SceneProgram field_scene = build_field_scene();
    checks.expect(frame(field_scene), "field scene frame");
    checks.expect(scene.read(kScreen, scene_native), "field scene read");
    const Digest field_sum = scene_checksum(scene_rgb555, scene_rgb24, scene_native);
    const f64 field_total = measure(kSceneIters, [&] { (void)frame(field_scene); });
    report("synthetic field scene frame", kSceneIters, field_total, field_sum);

    const SceneProgram battle_scene = build_battle_scene();
    checks.expect(frame(battle_scene), "battle scene frame");
    checks.expect(scene.read(kScreen, scene_native), "battle scene read");
    const Digest battle_sum = scene_checksum(scene_rgb555, scene_rgb24, scene_native);
    const f64 battle_total = measure(kSceneIters, [&] { (void)frame(battle_scene); });
    report("synthetic battle scene frame", kSceneIters, battle_total, battle_sum);
}

} // namespace bof3::video::bench
