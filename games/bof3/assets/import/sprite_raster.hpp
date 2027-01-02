#pragma once

#include <bof3/assets/formats/packed_sprite.hpp>

#include "area_sprites.hpp"
#include "pixel_decode.hpp"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <vector>

namespace bof3::assets::import::sprites {

using bof3::BattleClip;
using bof3::assets::formats::SpriteAnimation;
using bof3::assets::formats::SpriteCell;
using bof3::assets::formats::SpriteSection;
using bof3::assets::formats::SpriteSheet;
using sim::RenderImage;

constexpr u32 kSpriteCellBaseSize = 8u;
constexpr u32 kSpriteCellSizeMask = 3u;
constexpr u32 kSpriteCellHeightShift = 2u;
constexpr u32 kSpriteCellFlipFlag = 128u;
constexpr u32 kSpriteLoopDelayBit = 128u;
constexpr usize kRgbaBytesPerPixel = 4u;
constexpr usize kPartyGroupSize = 3u;
constexpr usize kSlotRyu = 0u;
constexpr usize kSlotNina = 1u;
constexpr usize kSlotRei = 2u;
constexpr usize kSlotTeepo = 3u;
constexpr usize kSlotMomo = 4u;
constexpr usize kSlotPeco = 5u;
constexpr usize kSlotGarr = 6u;

// BPLD group names identify characters by section. Garr and Momo have distinct ready poses.
constexpr usize ReadyRecord(char id) noexcept {
    constexpr usize kGarr = 5u, kMomo = 8u, kDefault = 4u;
    return id == '2' ? kGarr : id == '5' ? kMomo : kDefault;
}

struct FrameBounds {
    i32 left = std::numeric_limits<i32>::max();
    i32 top = std::numeric_limits<i32>::max();
    i32 right = std::numeric_limits<i32>::min();
    i32 bottom = std::numeric_limits<i32>::min();
};

inline i32 CellWidth(SpriteCell cell) noexcept {
    return static_cast<i32>(kSpriteCellBaseSize * (1u + (u32{cell.size_flags} & kSpriteCellSizeMask)));
}

inline i32 CellHeight(SpriteCell cell) noexcept {
    return static_cast<i32>(kSpriteCellBaseSize *
                            (1u + ((u32{cell.size_flags} >> kSpriteCellHeightShift) & kSpriteCellSizeMask)));
}

// A composed region can extend beyond the signed byte coordinates of the source cells.
struct RasterRegion {
    i32 x, y, u, v, w, h;
    bool flip = false;
};

inline void PaintRegion(RenderImage& image, const auto& sample, const FrameBounds& bounds, const RasterRegion& cell,
                        bool mirror) {
    const auto width = static_cast<u32>(cell.w);
    const auto height = static_cast<u32>(cell.h);
    const auto left = static_cast<u32>(cell.x - bounds.left);
    const auto top = static_cast<u32>(cell.y - bounds.top);
    for (u32 y = 0; y < height; ++y) {
        for (u32 x = 0; x < width; ++x) {
            const u32 color = sample(static_cast<u32>(cell.u) + x, static_cast<u32>(cell.v) + y);
            if (color == 0u) continue;
            const u32 local = cell.flip ? width - 1u - x : x;
            const u32 col = left + local;
            const usize row = top + y;
            const usize pixel = (row * image.width + (mirror ? image.width - 1u - col : col)) * kRgbaBytesPerPixel;
            WriteRgb555Rgba(image.rgba, pixel, color);
        }
    }
}

inline void PaintCell(RenderImage& image, const auto& sample, const FrameBounds& bounds, SpriteCell cell, bool mirror) {
    PaintRegion(image, sample, bounds,
                {cell.x, cell.y, cell.u, cell.v, CellWidth(cell), CellHeight(cell),
                 (cell.size_flags & kSpriteCellFlipFlag) != 0u},
                mirror);
}

inline void Extend(FrameBounds& bounds, Span<const SpriteCell> cells, i32 x = 0, i32 y = 0) noexcept {
    for (const auto cell : cells) {
        bounds.left = std::min<i32>(bounds.left, x + cell.x);
        bounds.top = std::min<i32>(bounds.top, y + cell.y);
        bounds.right = std::max(bounds.right, x + cell.x + CellWidth(cell));
        bounds.bottom = std::max(bounds.bottom, y + cell.y + CellHeight(cell));
    }
}

inline RenderImage Canvas(FrameBounds bounds) {
    RenderImage image{};
    image.width = static_cast<u32>(bounds.right - bounds.left);
    image.height = static_cast<u32>(bounds.bottom - bounds.top);
    image.rgba.resize(usize{image.width} * image.height * kRgbaBytesPerPixel);
    return image;
}

inline RenderImage Composite(Span<const SpriteCell> cells, bool mirror, const auto& sample, FrameBounds bounds = {}) {
    if (cells.empty()) throw std::runtime_error("missing sprite frame");
    Extend(bounds, cells);
    auto image = Canvas(bounds);
    for (const auto cell : cells) PaintCell(image, sample, bounds, cell, mirror);
    return image;
}

// The high delay bit signals a jump by step index. Repeated poses share pixels and retain their own duration.
inline std::vector<usize> ResolveFrames(const SpriteAnimation& clip, BattleClip& result, FrameBounds& bounds) {
    std::vector<Opt<u32>> mapped(clip.frames.size());
    std::vector<usize> frames;
    result.steps.reserve(clip.steps.size());
    for (const auto step : clip.steps) {
        if (step.delay >= kSpriteLoopDelayBit) {
            if (step.target >= result.steps.size()) throw std::runtime_error("invalid sprite loop");
            if (step.target) result.loop_start = result.steps[step.target - 1u].end_tick;
            break;
        }
        auto& index = mapped.at(step.target);
        if (!index) {
            index = static_cast<u32>(frames.size());
            frames.push_back(step.target);
            Extend(bounds, clip.frames.at(step.target));
        }
        result.steps.push_back({result.Duration() + step.delay, *index});
    }
    return frames;
}

// All poses use the same canvas to preserve offsets during playback.
inline BattleClip Animate(const SpriteAnimation& clip, bool mirror, const auto& sample,
                          FrameBounds* placement = nullptr) {
    BattleClip result;
    FrameBounds bounds;
    const auto frames = ResolveFrames(clip, result, bounds);
    if (placement != nullptr && bounds.left < bounds.right) {
        *placement = mirror ? FrameBounds{-bounds.right, bounds.top, -bounds.left, bounds.bottom} : bounds;
    }
    result.frames.reserve(frames.size());
    for (const auto frame : frames) result.frames.push_back(Composite(clip.frames.at(frame), mirror, sample, bounds));
    return result;
}

inline u8 SheetIndex(const SpriteSheet& sheet, const std::vector<u8>& pixels, u32 x, u32 y) {
    const usize width = usize{sheet.width_words} * 2u;
    if (pixels.empty() || x >= width || y >= sheet.height) throw std::runtime_error("invalid party image cell");
    return pixels[usize{y} * width + x];
}

inline auto FromSheet(const SpriteSection& section, usize record, bool reverse, const auto& draw,
                      const SpriteSheet* resident = nullptr, usize palette_index = 0) {
    const auto action = section.records.at(record);
    const auto& sheet = section.sheets.at(action.sheet);
    const auto& clip = section.animations.at(section.animation_slots.at(action.animation));
    const usize resolved_palette = palette_index < section.palettes.size() ? palette_index : 0u;
    const auto& palette = section.palettes.at(resolved_palette);
    const bool decodable = sheet.storage == 1u || sheet.storage == 2u;
    const auto pixels = decodable ? bof3::assets::formats::DecodeSpriteSheet(sheet) : std::vector<u8>{};
    const auto resident_pixels =
        resident && resident->storage == 1u ? bof3::assets::formats::DecodeSpriteSheet(*resident) : std::vector<u8>{};
    return draw(clip, (action.mirror != 0u) != reverse, [&](u32 x, u32 y) {
        if (resident && y >= sheet.height) {
            if (resident->storage != 1u) throw std::runtime_error("invalid party image cell");
            return palette.at(SheetIndex(*resident, resident_pixels, x, y));
        }
        return palette.at(SheetIndex(sheet, pixels, x, y));
    });
}

inline RenderImage Pose(const SpriteSection& section, usize record, usize frame, bool reverse = false,
                        usize palette_index = 0) {
    return FromSheet(
        section, record, reverse,
        [&](const auto& clip, bool mirror, const auto& sample) {
            return Composite(clip.frames.at(frame), mirror, sample);
        },
        nullptr, palette_index);
}

inline BattleClip Movement(const SpriteSection& section, usize record, bool reverse = false,
                           const SpriteSheet* resident = nullptr, usize palette_index = 0) {
    return FromSheet(
        section, record, reverse,
        [](const auto& clip, bool mirror, const auto& sample) { return Animate(clip, mirror, sample); }, resident,
        palette_index);
}

} // namespace bof3::assets::import::sprites
