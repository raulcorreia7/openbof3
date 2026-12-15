#include <content/retail/addresses.hpp>
#include <content/retail/packed_sprite.hpp>

#include "area_sprites.hpp"

#include <algorithm>
#include <array>
#include <limits>

namespace {

using namespace bof3::legacy;
using namespace content::retail;
using bof3::BattleAnimation;
using bof3::BattleClip;
using engine::sim::RenderImage;

struct FrameBounds {
    i32 left = std::numeric_limits<i32>::max();
    i32 top = std::numeric_limits<i32>::max();
    i32 right = std::numeric_limits<i32>::min();
    i32 bottom = std::numeric_limits<i32>::min();
};

i32 cell_width(SpriteCell cell) {
    return 8 * (1 + static_cast<i32>(cell.size_flags & 3u));
}

i32 cell_height(SpriteCell cell) {
    return 8 * (1 + static_cast<i32>((u32{cell.size_flags} >> 2u) & 3u));
}

// Storage type 1 packs three 5-bit palette indices in each little-endian word.
u32 color_index(const SpriteSheet& sheet, usize x, usize y) {
    const usize width = usize{sheet.width_words} * 2;
    if (sheet.storage != 1 || x >= width || y >= sheet.height) throw std::runtime_error("invalid party image cell");
    const usize pixel = y * width + x;
    const usize offset = pixel / 3 * 2;
    const u32 word =
        std::to_integer<u32>(sheet.body.at(offset)) | (std::to_integer<u32>(sheet.body.at(offset + 1)) << 8u);
    return (word >> ((pixel % 3) * 5)) & 31u;
}

void paint_cell(RenderImage& image, const auto& sample, const FrameBounds& bounds, SpriteCell cell, bool mirror) {
    const auto width = static_cast<u32>(cell_width(cell));
    const auto height = static_cast<u32>(cell_height(cell));
    const auto left = static_cast<u32>(cell.x - bounds.left);
    const auto top = static_cast<u32>(cell.y - bounds.top);
    for (u32 y = 0; y < height; ++y) {
        for (u32 x = 0; x < width; ++x) {
            const u32 color = sample(cell.u + x, cell.v + y);
            if (color == 0) continue;
            const u32 local = (cell.size_flags & 128u) != 0 ? width - 1 - x : x;
            const u32 col = left + local;
            const usize row = top + y;
            const usize pixel = (row * image.width + (mirror ? image.width - 1 - col : col)) * 4;
            for (u32 k = 0; k < 3; ++k)
                image.rgba[pixel + k] = static_cast<byte>(((color >> (k * 5)) & 31u) * 255 / 31);
            image.rgba[pixel + 3] = byte{255};
        }
    }
}

void extend(FrameBounds& bounds, Span<const SpriteCell> cells, i32 x = 0, i32 y = 0) {
    for (const auto cell : cells) {
        bounds.left = std::min<i32>(bounds.left, x + cell.x);
        bounds.top = std::min<i32>(bounds.top, y + cell.y);
        bounds.right = std::max(bounds.right, x + cell.x + cell_width(cell));
        bounds.bottom = std::max(bounds.bottom, y + cell.y + cell_height(cell));
    }
}

RenderImage canvas(FrameBounds bounds) {
    RenderImage image{};
    image.width = static_cast<u32>(bounds.right - bounds.left);
    image.height = static_cast<u32>(bounds.bottom - bounds.top);
    image.rgba.resize(usize{image.width} * image.height * 4);
    return image;
}

RenderImage composite(Span<const SpriteCell> cells, bool mirror, const auto& sample, FrameBounds bounds = {}) {
    if (cells.empty()) throw std::runtime_error("missing sprite frame");
    extend(bounds, cells);
    auto image = canvas(bounds);
    for (const auto cell : cells) paint_cell(image, sample, bounds, cell, mirror);
    return image;
}

// Render referenced frames once, sharing a canvas so local offsets survive playback.
// A high-bit delay is a jump to another step, including the final-pose holds on attacks.
BattleClip animate(const SpriteAnimation& clip, bool mirror, const auto& sample) {
    BattleClip result;
    std::vector<Opt<u32>> mapped(clip.frames.size());
    std::vector<usize> frames;
    FrameBounds bounds;
    for (const auto step : clip.steps) {
        if (step.delay >= 128) {
            if (step.target >= result.steps.size()) throw std::runtime_error("invalid sprite loop");
            if (step.target) result.loop_start = result.steps[step.target - 1].end_tick;
            break;
        }
        auto& index = mapped.at(step.target);
        if (!index) {
            index = static_cast<u32>(frames.size());
            frames.push_back(step.target);
            extend(bounds, clip.frames.at(step.target));
        }
        result.steps.push_back({result.duration() + step.delay, *index});
    }
    result.frames.reserve(frames.size());
    for (const auto frame : frames) result.frames.push_back(composite(clip.frames.at(frame), mirror, sample, bounds));
    return result;
}

// Storage type 2 contains LZSS tokens. The SDK's parse_sprite validates the stream
// and declared length, including back-references crossing the 512-byte window.
std::vector<u8> unpack_sheet(const SpriteSheet& sheet) {
    const usize count = usize{sheet.width_words} * 2 * sheet.height;
    std::vector<u8> pixels;
    std::array<u8, 512> window{};
    usize pos = 4;
    const auto read = [&] { return std::to_integer<u32>(sheet.body.at(pos++)); };
    const auto put = [&](u8 value) {
        window[(494 + pixels.size()) % window.size()] = value;
        pixels.push_back(value);
    };
    u32 flags = 0;
    while (pixels.size() < count) {
        if (flags <= 1) flags = 256u | read();
        if ((flags & 1u) != 0) {
            put(static_cast<u8>(read()));
        } else {
            const u32 lo = read();
            const u32 hi = read();
            const u32 start = lo | ((hi & 16u) << 4u);
            for (u32 j = 0; j < 3 + (hi & 15u); ++j) put(window[(start + j) % window.size()]);
        }
        flags >>= 1u;
    }
    return pixels;
}

auto from_sheet(const SpriteSection& section, usize record, bool reverse, const auto& draw,
                const SpriteSheet* resident = nullptr, usize palette_index = 0) {
    const auto action = section.records.at(record);
    const auto& sheet = section.sheets.at(action.sheet);
    const auto& clip = section.animations.at(section.animation_slots.at(action.animation));
    const usize resolved_palette = palette_index < section.palettes.size() ? palette_index : 0u;
    const auto& palette = section.palettes.at(resolved_palette);
    const auto pixels = sheet.storage == 2 ? unpack_sheet(sheet) : std::vector<u8>{};
    return draw(clip, (action.mirror != 0) != reverse, [&](u32 x, u32 y) {
        if (resident && y >= sheet.height) return palette.at(color_index(*resident, x, y));
        const auto index = pixels.empty() ? color_index(sheet, x, y) : pixels.at(usize{y} * sheet.width_words * 2 + x);
        return palette.at(index);
    });
}

RenderImage pose(const SpriteSection& section, usize record, usize frame, bool reverse = false,
                 usize palette_index = 0) {
    return from_sheet(
        section, record, reverse,
        [&](const auto& clip, bool mirror, const auto& sample) {
            return composite(clip.frames.at(frame), mirror, sample);
        },
        nullptr, palette_index);
}

BattleClip movement(const SpriteSection& section, usize record, bool reverse = false,
                    const SpriteSheet* resident = nullptr, usize palette_index = 0) {
    return from_sheet(
        section, record, reverse,
        [](const auto& clip, bool mirror, const auto& sample) { return animate(clip, mirror, sample); }, resident,
        palette_index);
}

constexpr u32 upload = 0x0e001000;
constexpr u32 palette = 0x80035800;

} // namespace

namespace bof3::legacy {

AreaSprites::AreaSprites(const EmiArchive& archive)
    : table(parse_actors(entry(archive, usa_addresses.actors))),
      scripts(parse_script(entry(archive, usa_addresses.area_script))),
      texture(parse_texture(upload, entry(archive, upload, 3))),
      colors(parse_palette(palette, entry(archive, palette))) {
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
    if (actor == table.actors.end() || actor->texture_page < 7 || actor->texture_mode == 0)
        throw std::runtime_error("invalid area actor " + std::to_string(actor_id));
    const auto& section = scripts.sections()[actor->script_section];
    const auto& clip = section.records.at(section.slots.at(slot));
    if (!clip) throw std::runtime_error("missing area actor pose");
    // All four modes use 8-bit texels. CLUT selectors are measured in palettes of different widths.
    constexpr std::array<u32, 5> widths{0, 256, 32, 64, 128};
    const u32 base_color = widths.at(actor->texture_mode) * actor->clut_select;
    if (base_color < 4096) throw std::runtime_error("invalid area palette");
    const u32 base_x = (u32{actor->texture_page} - 7) * 64;
    return draw(*clip, [&](u32 x, u32 y) {
        const u32 offset = (y + actor->texture_v) * texture.image.width + base_x + x / 2;
        const u32 word = texture.image.words.at(offset);
        const u32 index = (word >> ((x & 1u) * 8u)) & 255u;
        return colors.colors.at(base_color - 4096 + index);
    });
}

RenderImage AreaSprites::render(u16 actor_id, usize slot, bool mirror, usize frame) const {
    return from_area(actor_id, slot, [&](const auto& clip, const auto& sample) {
        return composite(clip.frames.at(frame), mirror, sample);
    });
}

BattleClip AreaSprites::animation(u16 actor_id, usize slot) const {
    return from_area(actor_id, slot, [](const auto& clip, const auto& sample) { return animate(clip, false, sample); });
}

// Synchronized components share a timer and a local pivot. Preserve the union
// of their bounds across the cycle so the image never shifts between frames.
BattleClip AreaSprites::layered_animation(Span<const SpriteLayer> layers) const {
    BattleClip result;
    FrameBounds bounds;
    for (const auto layer : layers) {
        from_area(layer.actor, layer.slot, [&](const auto& clip, const auto&) {
            const bool first = result.steps.empty();
            if (clip.steps.empty() || (!first && clip.steps.size() != result.steps.size()))
                throw std::runtime_error("incompatible boss animation");
            u32 tick = 0;
            for (usize i = 0; i < clip.steps.size(); ++i) {
                const auto step = clip.steps[i];
                tick += step.delay;
                if (step.delay >= 128 || (!first && tick != result.steps[i].end_tick))
                    throw std::runtime_error("invalid boss animation timing");
                if (first) result.steps.push_back({tick, static_cast<u32>(i)});
                const auto& cells = clip.frames.at(step.target);
                if (cells.empty()) throw std::runtime_error("missing boss layer");
                extend(bounds, cells, layer.x, layer.y);
            }
        });
    }
    if (layers.empty() || bounds.right - bounds.left > 1024 || bounds.bottom - bounds.top > 512)
        throw std::runtime_error("invalid boss bounds");
    result.frames.resize(result.steps.size(), canvas(bounds));
    for (const auto layer : layers) {
        auto local = bounds;
        local.left -= layer.x;
        local.top -= layer.y;
        from_area(layer.actor, layer.slot, [&](const auto& clip, const auto& sample) {
            for (usize i = 0; i < clip.steps.size(); ++i)
                for (const auto& cell : clip.frames.at(clip.steps[i].target))
                    paint_cell(result.frames[i], sample, local, cell, false);
        });
    }
    return result;
}

} // namespace bof3::legacy

namespace {

std::vector<RenderImage> party_sprites(const DiscCueReader& disc, std::vector<BattleAnimation>* animations) {
    // Records 6 and 14 face left. Use the same orientation for standing and walking.
    constexpr usize stride = 9;
    constexpr usize battle = stride * 3;
    constexpr usize dragons = battle + 7;
    constexpr usize total_slots = 64;
    std::vector<RenderImage> result(dragons);
    result.reserve(total_slots);
    if (animations) animations->resize(total_slots);
    const auto group = [&](StrView path) {
        const auto archive = read_archive(disc, path);
        return parse_packed_sprite(entry(archive, usa_addresses.sprite_magic, 1));
    };
    const auto assign = [&](const Str& suffix, std::array<Opt<usize>, 3> positions) {
        const auto packed = group("bin/plchar/pl" + suffix);
        const auto combat = group("bin/bplchar/bpld" + suffix);
        const auto parts = packed.sprite().sections();
        const auto poses = combat.sprite().sections();
        if (parts.size() != positions.size() || poses.size() != positions.size())
            throw std::runtime_error("invalid party sprite group");
        for (usize i = 0; i < parts.size(); ++i) {
            if (!positions[i]) continue;
            const usize slot = *positions[i];
            // Some groups end their record directory early. Mirror the opposite walk in that case.
            const bool reverse = parts[i].records.size() <= 14;
            const usize walk = reverse ? 10 : 14;
            try {
                result[slot] = pose(parts[i], 6, 0);
                result[stride + slot] = pose(parts[i], walk, 2, reverse);
                result[2 * stride + slot] = pose(parts[i], walk, 4, reverse);
                // Right-facing battle stances in party order. Momo and Garr use different records.
                constexpr std::array<usize, 7> ready{4, 4, 4, 4, 8, 4, 5};
                result[battle + slot] = pose(poses[i], ready.at(slot), 0);
                if (animations) {
                    auto& action = animations->at(battle + slot);
                    action.idle = movement(poses[i], ready.at(slot));
                    action.attack = movement(poses[i], 12);
                }
            } catch (const std::exception& e) {
                throw std::runtime_error(suffix + " section " + std::to_string(i) + ": " + e.what());
            }
        }
    };
    assign("012.emi", {0, 1, 6});            // Ryu, Nina, Garr
    assign("034.emi", {std::nullopt, 3, 2}); // Teepo, Rei
    assign("567.emi", {4, 5, std::nullopt}); // Momo, Peco
    // The first area000 shop and inn are actor IDs 0x1ff and 0x1fe in the service table.
    const AreaSprites actors(read_archive(disc, "bin/world00/area000.emi"));
    result.at(7) = actors.render(511, 1, true);
    result.at(8) = actors.render(510, 1, true);

    // DRG00 through DRG08 contain raw, single-section sprites. Pose zero uses palette zero.
    const auto dragon_pose = [&](const Str& path, bool mirror) {
        const auto archive = read_archive(disc, path);
        const auto data = parse_sprite(entry(archive, usa_addresses.sprites.front()));
        if (data.sections().size() != 1) throw std::runtime_error("invalid dragon sprite " + path);
        const auto& part = data.sections().front();
        if (animations) {
            auto& action = animations->at(result.size());
            action.idle = movement(part, 0, mirror);
            // DRG04 uploads 208 rows. Three 16x8 eye cells at (224,208),
            // (224,216) and (240,208) remain resident from its 224-row idle sheet.
            const auto* resident = result.size() == dragons + 4 ? &part.sheets.at(part.records.at(0).sheet) : nullptr;
            action.attack = movement(part, 12, mirror, resident);
        }
        return pose(part, 0, 0, mirror);
    };
    for (u32 form = 0; form < 9; ++form)
        result.push_back(dragon_pose("bin/bplchar/drg0" + std::to_string(form) + "_00.emi", form == 7));

    // The Dauna Mine Whelp has separate field and combat drawings.
    const AreaSprites mine(read_archive(disc, "bin/world00/area002.emi"));
    result.push_back(mine.render(404));
    result.push_back(mine.render(404, 1, false, 0));
    result.push_back(mine.render(404, 1, false, 3));
    result.push_back(dragon_pose("bin/bplchar/papyd00.emi", false));

    // Scene_InitOpeningParty loads Teepo, Rei and Ryu in pajamas (character 9).
    const auto cabin = group("bin/plchar/pl349.emi");
    const auto sections = cabin.sprite().sections();
    if (sections.size() != 3) throw std::runtime_error("invalid cabin sprite group");
    const auto& pajamas = sections[2];
    result.push_back(pose(pajamas, 6, 0));
    result.push_back(pose(pajamas, 14, 2));
    result.push_back(pose(pajamas, 14, 4));

    // Append extended battle sprites at slots 50..63 without altering indices 0..49.
    const auto decode_section_battle = [&](const SpriteSection& section, usize idle_rec, usize attack_rec, bool mirror,
                                           usize palette_index, const SpriteSheet* resident,
                                           BattleAnimation* out_anim) {
        const usize resolved_idle = idle_rec < section.records.size() ? idle_rec : 0u;
        const usize resolved_attack = attack_rec < section.records.size() ? attack_rec : resolved_idle;
        RenderImage img = pose(section, resolved_idle, 0, mirror, palette_index);
        if (out_anim) {
            out_anim->idle = movement(section, resolved_idle, mirror, nullptr, palette_index);
            try {
                out_anim->attack = movement(section, resolved_attack, mirror, resident, palette_index);
            } catch (const std::exception&) {
                out_anim->attack = out_anim->idle;
            }
        }
        return img;
    };

    const auto append_safe = [&](const auto& load_fn) {
        const usize slot_idx = result.size();
        RenderImage img{};
        BattleAnimation anim{};
        try {
            img = load_fn(animations ? &anim : nullptr);
        } catch (const std::exception&) {
            img = {};
            anim = {};
        }
        result.push_back(std::move(img));
        if (animations && slot_idx < animations->size()) animations->at(slot_idx) = std::move(anim);
    };

    // Slot 50: Pajama Ryu battle stance (character 9 in bpld349.emi section 2).
    append_safe([&](BattleAnimation* anim) {
        const auto battle_cabin = group("bin/bplchar/bpld349.emi");
        const auto battle_sections = battle_cabin.sprite().sections();
        if (battle_sections.size() <= 2u) throw std::runtime_error("missing pajama battle section");
        return decode_section_battle(battle_sections[2], 4, 12, false, 0, nullptr, anim);
    });

    // Slots 51..52: Adult Ryu (char 7) and Adult Nina (char 8) from bpld278.emi (Garr, Adult Ryu, Adult Nina).
    Opt<PackedSprite> adult_group;
    try {
        adult_group.emplace(group("bin/bplchar/bpld278.emi"));
    } catch (const std::exception&) {
        adult_group.reset();
    }
    append_safe([&](BattleAnimation* anim) {
        if (!adult_group || adult_group->sprite().sections().size() <= 1u)
            throw std::runtime_error("missing adult Ryu battle archive");
        return decode_section_battle(adult_group->sprite().sections()[1], 4, 12, false, 0, nullptr, anim);
    });
    append_safe([&](BattleAnimation* anim) {
        if (!adult_group || adult_group->sprite().sections().size() <= 2u)
            throw std::runtime_error("missing adult Nina battle archive");
        return decode_section_battle(adult_group->sprite().sections()[2], 4, 12, false, 0, nullptr, anim);
    });

    // Slot 53: Kaiser Dragon battle sprite from bin/bmagic/kaizar_d.emi (script + 8-bit VRAM texture + 256-color CLUT).
    append_safe([&](BattleAnimation* anim) {
        constexpr u32 kKaiserUpload = 0x0a000400u;
        constexpr u32 kKaiserPalette = 0x80033c00u;
        Opt<EmiArchive> archive;
        for (const StrView path : {"bin/bmagic/kaizar_d.emi", "bin/bmagic/kaizar_n.emi", "bin/bmagic/kaizar_f.emi"}) {
            try {
                archive.emplace(read_archive(disc, path));
                break;
            } catch (const std::exception&) {
                archive.reset();
            }
        }
        if (!archive) throw std::runtime_error("missing Kaiser Dragon archive");
        const auto script = parse_script(entry(*archive, usa_addresses.sprite_magic, 0));
        const auto tex = parse_texture(kKaiserUpload, entry(*archive, kKaiserUpload, 3));
        const auto pal = parse_palette(kKaiserPalette, entry(*archive, kKaiserPalette, 0));
        if (script.sections().empty()) throw std::runtime_error("empty Kaiser Dragon script");
        const auto& section = script.sections().front();
        const auto sample = [&](u32 x, u32 y) -> u32 {
            const u32 col = x / 2u;
            if (y >= tex.image.height || col >= tex.image.width) return 0u;
            const u32 word = tex.image.words[usize{y} * tex.image.width + col];
            const u32 index = (word >> ((x & 1u) * 8u)) & 255u;
            return index < pal.colors.size() ? u32{pal.colors[index]} : 0u;
        };
        const SpriteAnimation* idle_clip = nullptr;
        const SpriteAnimation* attack_clip = nullptr;
        for (const u16 slot : section.slots) {
            const auto& rec = section.records.at(slot);
            if (!rec || rec->frames.empty() || rec->frames.front().empty()) continue;
            if (!idle_clip) {
                idle_clip = &*rec;
            } else if (!attack_clip && &*rec != idle_clip) {
                attack_clip = &*rec;
                break;
            }
        }
        if (!idle_clip) throw std::runtime_error("missing Kaiser Dragon frames");
        RenderImage img = composite(idle_clip->frames.front(), false, sample);
        if (anim) {
            const auto build_clip = [&](const SpriteAnimation& src) {
                try {
                    return animate(src, false, sample);
                } catch (const std::exception&) {
                    BattleClip fallback;
                    fallback.frames.push_back(composite(src.frames.front(), false, sample));
                    fallback.steps.push_back({8u, 0u});
                    return fallback;
                }
            };
            anim->idle = build_clip(*idle_clip);
            anim->attack = attack_clip ? build_clip(*attack_clip) : anim->idle;
        }
        return img;
    });

    // Slot 54: Rei Weretiger battle sprite (bin/bplchar/rtd00.emi single-section battle sprite).
    append_safe([&](BattleAnimation* anim) {
        Opt<EmiArchive> archive;
        for (const StrView path : {"bin/bplchar/rtd00.emi", "bin/bplchar/rtd01.emi"}) {
            try {
                archive.emplace(read_archive(disc, path));
                break;
            } catch (const std::exception&) {
                archive.reset();
            }
        }
        if (!archive) throw std::runtime_error("missing Weretiger battle archive");
        const auto data = parse_sprite(entry(*archive, usa_addresses.sprites.front()));
        if (data.sections().empty()) throw std::runtime_error("invalid Weretiger sprite");
        const auto& part = data.sections().front();
        return decode_section_battle(part, 4, 12, false, 0, nullptr, anim);
    });

    // Slots 55..63: Alternate elemental/paired dragon palettes for drg00..drg08 (palette row 1).
    for (u32 form = 0; form < 9; ++form) {
        append_safe([&](BattleAnimation* anim) {
            const Str path = "bin/bplchar/drg0" + std::to_string(form) + "_00.emi";
            const auto archive = read_archive(disc, path);
            const auto data = parse_sprite(entry(archive, usa_addresses.sprites.front()));
            if (data.sections().size() != 1) throw std::runtime_error("invalid dragon sprite " + path);
            const auto& part = data.sections().front();
            const usize alt_palette = part.palettes.size() > 1 ? 1u : 0u;
            const auto* resident = form == 4u ? &part.sheets.at(part.records.at(0).sheet) : nullptr;
            return decode_section_battle(part, 0, 12, form == 7u, alt_palette, resident, anim);
        });
    }

    return result;
}

} // namespace

void bof3::legacy::load_battle_party(const DiscCueReader& disc, GameContent& content) {
    content.sprites = party_sprites(disc, &content.party_animations);
}

extern "C" bool engine_load_sprites(const char* source, std::vector<engine::sim::RenderImage>* sprites,
                                    engine::core::Str* error) {
    return bof3::legacy::load_catalog(source, sprites, error,
                                      [](const DiscCueReader& disc) { return party_sprites(disc, nullptr); });
}
