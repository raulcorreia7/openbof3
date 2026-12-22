#include <bof3/content/retail/addresses.hpp>

#include "sprite_raster.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace bof3::importer {
namespace {

using namespace bof3::retail;
using sim::RenderImage;
using sprites::FrameBounds;
using sprites::kSpriteLoopDelayBit;

constexpr u32 kAreaUploadAddr = 0x0e001000u;
constexpr u32 kAreaPaletteAddr = 0x80035800u;
constexpr u16 kAreaMinTexPage = 7u;
constexpr u32 kAreaTexPageWords = 64u;
constexpr u32 kAreaPaletteBase = 4096u;
constexpr i32 kMaxLayeredWidth = 1024;
constexpr i32 kMaxLayeredHeight = 512;

void accumulate_layer_bounds(const SpriteAnimation& clip, SpriteLayer layer, BattleClip& result, FrameBounds& bounds) {
    const bool first = result.steps.empty();
    if (clip.steps.empty() || (!first && clip.steps.size() != result.steps.size())) {
        throw std::runtime_error("incompatible boss animation");
    }
    u32 tick = 0;
    for (usize i = 0; i < clip.steps.size(); ++i) {
        const auto step = clip.steps[i];
        tick += step.delay;
        if (step.delay >= kSpriteLoopDelayBit || (!first && tick != result.steps[i].end_tick)) {
            throw std::runtime_error("invalid boss animation timing");
        }
        if (first) result.steps.push_back({tick, static_cast<u32>(i)});
        const auto& cells = clip.frames.at(step.target);
        if (cells.empty()) throw std::runtime_error("missing boss layer");
        sprites::extend(bounds, cells, layer.x, layer.y);
    }
}

} // namespace

AreaSprites::AreaSprites(const EmiArchive& archive)
    : table(parse_actors(entry(archive, usa_addresses.actors))),
      scripts(parse_script(entry(archive, usa_addresses.area_script))),
      texture(parse_texture(kAreaUploadAddr, entry(archive, kAreaUploadAddr, 3u))),
      colors(parse_palette(kAreaPaletteAddr, entry(archive, kAreaPaletteAddr))) {
    table.validate_sections(scripts.sections().size());
}

bool AreaSprites::available(u16 actor_id, usize slot) const {
    const auto actor = std::ranges::find(table.actors, actor_id, &ActorDefinition::id);
    if (actor == table.actors.end()) return false;
    const auto& section = scripts.sections()[actor->script_section];
    if (slot >= section.slots.size()) return false;
    const auto& clip = section.records.at(section.slots[slot]);
    return clip && !clip->frames.empty() && !clip->frames.front().empty();
}

template <class Draw> auto AreaSprites::from_area(u16 actor_id, usize slot, const Draw& draw) const {
    const auto actor = std::ranges::find(table.actors, actor_id, &ActorDefinition::id);
    if (actor == table.actors.end() || actor->texture_page < kAreaMinTexPage || actor->texture_mode == 0u) {
        throw std::runtime_error("invalid area actor " + std::to_string(actor_id));
    }
    const auto& section = scripts.sections()[actor->script_section];
    const auto& clip = section.records.at(section.slots.at(slot));
    if (!clip) throw std::runtime_error("missing area actor pose");
    // All four modes use 8-bit texels. CLUT selectors are measured in palettes of different widths.
    constexpr std::array<u32, 5> kPaletteWidths{0u, 256u, 32u, 64u, 128u};
    const u32 base_color = kPaletteWidths.at(actor->texture_mode) * actor->clut_select;
    if (base_color < kAreaPaletteBase) throw std::runtime_error("invalid area palette");
    const u32 base_x = (u32{actor->texture_page} - kAreaMinTexPage) * kAreaTexPageWords;
    return draw(*clip, [&](u32 x, u32 y) {
        const u32 offset = (y + actor->texture_v) * texture.image.width + base_x + x / 2u;
        const u32 word = texture.image.words.at(offset);
        const u32 index = (word >> ((x & 1u) * 8u)) & 0xFFu;
        return colors.colors.at(base_color - kAreaPaletteBase + index);
    });
}

RenderImage AreaSprites::render(u16 actor_id, usize slot, bool mirror, usize frame) const {
    return from_area(actor_id, slot, [&](const auto& clip, const auto& sample) {
        return sprites::composite(clip.frames.at(frame), mirror, sample);
    });
}

BattleClip AreaSprites::animation(u16 actor_id, usize slot) const {
    return from_area(actor_id, slot,
                     [](const auto& clip, const auto& sample) { return sprites::animate(clip, false, sample); });
}

// Synchronized components share a timer and a local pivot. Preserve the union
// of their bounds across the cycle so the image never shifts between frames.
BattleClip AreaSprites::layered_animation(Span<const SpriteLayer> layers) const {
    BattleClip result;
    FrameBounds bounds;
    for (const auto layer : layers) {
        from_area(layer.actor, layer.slot,
                  [&](const auto& clip, const auto&) { accumulate_layer_bounds(clip, layer, result, bounds); });
    }
    if (layers.empty() || bounds.right - bounds.left > kMaxLayeredWidth ||
        bounds.bottom - bounds.top > kMaxLayeredHeight) {
        throw std::runtime_error("invalid boss bounds");
    }
    result.frames.resize(result.steps.size(), sprites::canvas(bounds));
    for (const auto layer : layers) {
        auto local = bounds;
        local.left -= layer.x;
        local.top -= layer.y;
        from_area(layer.actor, layer.slot, [&](const auto& clip, const auto& sample) {
            for (usize i = 0; i < clip.steps.size(); ++i) {
                for (const auto& cell : clip.frames.at(clip.steps[i].target)) {
                    sprites::paint_cell(result.frames[i], sample, local, cell, false);
                }
            }
        });
    }
    return result;
}

} // namespace bof3::importer
