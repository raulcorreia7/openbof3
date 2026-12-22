#include <bof3/content/retail/addresses.hpp>

#include "sprite_raster.hpp"

#include <array>
#include <stdexcept>

namespace {

using namespace bof3::importer;
using namespace bof3::retail;
using bof3::BattleAnimation;
using bof3::BattleClip;
using sim::RenderImage;
using sprites::animate;
using sprites::composite;
using sprites::movement;
using sprites::pose;

constexpr usize kFieldStride = 9u;
constexpr usize kBattleBase = kFieldStride * 3u;
constexpr usize kDragonBase = kBattleBase + 7u;
constexpr usize kTotalSlots = 64u;
constexpr u32 kDragonFormCount = 9u;
constexpr u32 kMirroredDragonForm = 7u;
constexpr u32 kResidentEyeDragonForm = 4u;
constexpr usize kStandRecord = 6u;
constexpr usize kWalkRecordDefault = 14u;
constexpr usize kWalkRecordFallback = 10u;
constexpr usize kAttackRecord = 12u;
constexpr u16 kShopActorId = 511u;
constexpr u16 kInnActorId = 510u;
constexpr u16 kMineWhelpActorId = 404u;
constexpr u32 kKaiserUploadAddr = 0x0a000400u;
constexpr u32 kKaiserPaletteAddr = 0x80033c00u;
constexpr u32 kFallbackFrameTicks = 8u;

PackedSprite read_packed_group(const CatalogSource& disc, StrView path) {
    const auto archive = read_archive(disc, path);
    return parse_packed_sprite(entry(archive, usa_addresses.sprite_magic, 1u));
}

Opt<EmiArchive> try_read_first_archive(const CatalogSource& disc, Span<const StrView> paths) {
    for (const StrView path : paths) {
        try {
            return read_archive(disc, path);
        } catch (const std::exception& ignored) {
            // Try fallback candidate archive paths.
            (void)ignored;
        }
    }
    return std::nullopt;
}

RenderImage decode_section_battle(const SpriteSection& section, usize idle_rec, usize attack_rec, bool mirror,
                                  usize palette_index, const SpriteSheet* resident, BattleAnimation* out_anim) {
    const usize resolved_idle = idle_rec < section.records.size() ? idle_rec : 0u;
    const usize resolved_attack = attack_rec < section.records.size() ? attack_rec : resolved_idle;
    RenderImage img = pose(section, resolved_idle, 0u, mirror, palette_index);
    if (out_anim) {
        out_anim->idle = movement(section, resolved_idle, mirror, nullptr, palette_index);
        try {
            out_anim->attack = movement(section, resolved_attack, mirror, resident, palette_index);
        } catch (const std::exception&) {
            out_anim->attack = out_anim->idle;
        }
    }
    return img;
}

void append_safe(std::vector<RenderImage>& result, std::vector<BattleAnimation>* animations, const auto& load_fn) {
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
}

void assign_party_group(const CatalogSource& disc, std::vector<RenderImage>& result,
                        std::vector<BattleAnimation>* animations, const Str& suffix,
                        std::array<Opt<usize>, 3> positions) {
    // Right-facing battle stances in party order. Momo and Garr use different records.
    constexpr std::array<usize, 7> kReadyRecords{4u, 4u, 4u, 4u, 8u, 4u, 5u};
    const auto packed = read_packed_group(disc, "bin/plchar/pl" + suffix);
    const auto combat = read_packed_group(disc, "bin/bplchar/bpld" + suffix);
    const auto parts = packed.sprite().sections();
    const auto poses = combat.sprite().sections();
    if (parts.size() != positions.size() || poses.size() != positions.size()) {
        throw std::runtime_error("invalid party sprite group");
    }
    for (usize i = 0; i < parts.size(); ++i) {
        if (!positions[i]) continue;
        const usize slot = *positions[i];
        // Some groups end their record directory early. Mirror the opposite walk in that case.
        const bool reverse = parts[i].records.size() <= kWalkRecordDefault;
        const usize walk = reverse ? kWalkRecordFallback : kWalkRecordDefault;
        try {
            result[slot] = pose(parts[i], kStandRecord, 0u);
            result[kFieldStride + slot] = pose(parts[i], walk, 2u, reverse);
            result[2u * kFieldStride + slot] = pose(parts[i], walk, 4u, reverse);
            result[kBattleBase + slot] = pose(poses[i], kReadyRecords.at(slot), 0u);
            if (animations) {
                auto& action = animations->at(kBattleBase + slot);
                action.idle = movement(poses[i], kReadyRecords.at(slot));
                action.attack = movement(poses[i], kAttackRecord);
            }
        } catch (const std::exception& e) {
            throw std::runtime_error(suffix + " section " + std::to_string(i) + ": " + e.what());
        }
    }
}

RenderImage load_dragon_pose(const CatalogSource& disc, std::vector<RenderImage>& result,
                             std::vector<BattleAnimation>* animations, const Str& path, bool mirror) {
    const auto archive = read_archive(disc, path);
    const auto data = parse_sprite(entry(archive, usa_addresses.sprites.front()));
    if (data.sections().size() != 1u) throw std::runtime_error("invalid dragon sprite " + path);
    const auto& part = data.sections().front();
    if (animations) {
        auto& action = animations->at(result.size());
        action.idle = movement(part, 0u, mirror);
        // DRG04 uploads 208 rows. Three 16x8 eye cells at (224,208),
        // (224,216) and (240,208) remain resident from its 224-row idle sheet.
        const bool use_resident = result.size() == kDragonBase + kResidentEyeDragonForm;
        const auto* resident = use_resident ? &part.sheets.at(part.records.at(0).sheet) : nullptr;
        action.attack = movement(part, kAttackRecord, mirror, resident);
    }
    return pose(part, 0u, 0u, mirror);
}

void select_kaiser_clips(const ScriptSection& section, const SpriteAnimation*& idle_clip,
                         const SpriteAnimation*& attack_clip) {
    for (const u16 slot : section.slots) {
        const auto& rec = section.records.at(slot);
        if (!rec || rec->frames.empty() || rec->frames.front().empty()) continue;
        if (!idle_clip) {
            idle_clip = &*rec;
        } else if (!attack_clip && &*rec != idle_clip) {
            attack_clip = &*rec;
            return;
        }
    }
}

RenderImage load_kaiser_dragon(const CatalogSource& disc, BattleAnimation* anim) {
    constexpr std::array<StrView, 3> kPaths{"bin/bmagic/kaizar_d.emi", "bin/bmagic/kaizar_n.emi",
                                            "bin/bmagic/kaizar_f.emi"};
    const auto archive = try_read_first_archive(disc, kPaths);
    if (!archive) throw std::runtime_error("missing Kaiser Dragon archive");
    const auto script = parse_script(entry(*archive, usa_addresses.sprite_magic, 0u));
    const auto tex = parse_texture(kKaiserUploadAddr, entry(*archive, kKaiserUploadAddr, 3u));
    const auto pal = parse_palette(kKaiserPaletteAddr, entry(*archive, kKaiserPaletteAddr, 0u));
    if (script.sections().empty()) throw std::runtime_error("empty Kaiser Dragon script");
    const auto sample = [&](u32 x, u32 y) -> u32 {
        const u32 col = x / 2u;
        if (y >= tex.image.height || col >= tex.image.width) return 0u;
        const u32 word = tex.image.words[usize{y} * tex.image.width + col];
        const u32 index = (word >> ((x & 1u) * 8u)) & 0xFFu;
        return index < pal.colors.size() ? u32{pal.colors[index]} : 0u;
    };
    const SpriteAnimation* idle_clip = nullptr;
    const SpriteAnimation* attack_clip = nullptr;
    select_kaiser_clips(script.sections().front(), idle_clip, attack_clip);
    if (!idle_clip) throw std::runtime_error("missing Kaiser Dragon frames");
    RenderImage img = composite(idle_clip->frames.front(), false, sample);
    if (anim) {
        const auto build_clip = [&](const SpriteAnimation& src) {
            try {
                return animate(src, false, sample);
            } catch (const std::exception&) {
                BattleClip fallback;
                fallback.frames.push_back(composite(src.frames.front(), false, sample));
                fallback.steps.push_back({kFallbackFrameTicks, 0u});
                return fallback;
            }
        };
        anim->idle = build_clip(*idle_clip);
        anim->attack = attack_clip ? build_clip(*attack_clip) : anim->idle;
    }
    return img;
}

void append_extended_sprites(const CatalogSource& disc, std::vector<RenderImage>& result,
                             std::vector<BattleAnimation>* animations) {
    // Slot 50: Pajama Ryu battle stance (character 9 in bpld349.emi section 2).
    append_safe(result, animations, [&](BattleAnimation* anim) {
        const auto battle_cabin = read_packed_group(disc, "bin/bplchar/bpld349.emi");
        const auto battle_sections = battle_cabin.sprite().sections();
        if (battle_sections.size() <= 2u) throw std::runtime_error("missing pajama battle section");
        return decode_section_battle(battle_sections[2], 4u, kAttackRecord, false, 0u, nullptr, anim);
    });
    // Slots 51..52: Adult Ryu (char 7) and Adult Nina (char 8) from bpld278.emi.
    Opt<PackedSprite> adult_group;
    try {
        adult_group.emplace(read_packed_group(disc, "bin/bplchar/bpld278.emi"));
    } catch (const std::exception&) {
        adult_group.reset();
    }
    for (const usize section_idx : {usize{1}, usize{2}}) {
        append_safe(result, animations, [&](BattleAnimation* anim) {
            if (!adult_group || adult_group->sprite().sections().size() <= section_idx) {
                throw std::runtime_error("missing adult party battle archive");
            }
            return decode_section_battle(adult_group->sprite().sections()[section_idx], 4u, kAttackRecord, false, 0u,
                                         nullptr, anim);
        });
    }
    // Slot 53: Kaiser Dragon battle sprite.
    append_safe(result, animations, [&](BattleAnimation* anim) { return load_kaiser_dragon(disc, anim); });
    // Slot 54: Rei Weretiger battle sprite.
    append_safe(result, animations, [&](BattleAnimation* anim) {
        constexpr std::array<StrView, 2> kPaths{"bin/bplchar/rtd00.emi", "bin/bplchar/rtd01.emi"};
        const auto archive = try_read_first_archive(disc, kPaths);
        if (!archive) throw std::runtime_error("missing Weretiger battle archive");
        const auto data = parse_sprite(entry(*archive, usa_addresses.sprites.front()));
        if (data.sections().empty()) throw std::runtime_error("invalid Weretiger sprite");
        return decode_section_battle(data.sections().front(), 4u, kAttackRecord, false, 0u, nullptr, anim);
    });
    // Slots 55..63: Alternate elemental/paired dragon palettes for drg00..drg08 (palette row 1).
    for (u32 form = 0; form < kDragonFormCount; ++form) {
        append_safe(result, animations, [&, form](BattleAnimation* anim) {
            const Str path = "bin/bplchar/drg0" + std::to_string(form) + "_00.emi";
            const auto archive = read_archive(disc, path);
            const auto data = parse_sprite(entry(archive, usa_addresses.sprites.front()));
            if (data.sections().size() != 1u) throw std::runtime_error("invalid dragon sprite " + path);
            const auto& part = data.sections().front();
            const usize alt_palette = part.palettes.size() > 1u ? 1u : 0u;
            const auto* resident = form == kResidentEyeDragonForm ? &part.sheets.at(part.records.at(0).sheet) : nullptr;
            return decode_section_battle(part, 0u, kAttackRecord, form == kMirroredDragonForm, alt_palette, resident,
                                         anim);
        });
    }
}

std::vector<RenderImage> party_sprites(const CatalogSource& disc, std::vector<BattleAnimation>* animations) {
    // Records 6 and 14 face left. Use the same orientation for standing and walking.
    std::vector<RenderImage> result(kDragonBase);
    result.reserve(kTotalSlots);
    if (animations) animations->resize(kTotalSlots);
    assign_party_group(disc, result, animations, "012.emi", {0, 1, 6});            // Ryu, Nina, Garr
    assign_party_group(disc, result, animations, "034.emi", {std::nullopt, 3, 2}); // Teepo, Rei
    assign_party_group(disc, result, animations, "567.emi", {4, 5, std::nullopt}); // Momo, Peco
    // The first area000 shop and inn are actor IDs 0x1ff and 0x1fe in the service table.
    const AreaSprites actors(read_archive(disc, "bin/world00/area000.emi"));
    result.at(7) = actors.render(kShopActorId, 1u, true);
    result.at(8) = actors.render(kInnActorId, 1u, true);

    for (u32 form = 0; form < kDragonFormCount; ++form) {
        const Str path = "bin/bplchar/drg0" + std::to_string(form) + "_00.emi";
        result.push_back(load_dragon_pose(disc, result, animations, path, form == kMirroredDragonForm));
    }
    // The Dauna Mine Whelp has separate field and combat drawings.
    const AreaSprites mine(read_archive(disc, "bin/world00/area002.emi"));
    result.push_back(mine.render(kMineWhelpActorId));
    result.push_back(mine.render(kMineWhelpActorId, 1u, false, 0u));
    result.push_back(mine.render(kMineWhelpActorId, 1u, false, 3u));
    result.push_back(load_dragon_pose(disc, result, animations, "bin/bplchar/papyd00.emi", false));

    // Scene_InitOpeningParty loads Teepo, Rei and Ryu in pajamas (character 9).
    const auto cabin = read_packed_group(disc, "bin/plchar/pl349.emi");
    const auto sections = cabin.sprite().sections();
    if (sections.size() != 3u) throw std::runtime_error("invalid cabin sprite group");
    const auto& pajamas = sections[2];
    result.push_back(pose(pajamas, kStandRecord, 0u));
    result.push_back(pose(pajamas, kWalkRecordDefault, 2u));
    result.push_back(pose(pajamas, kWalkRecordDefault, 4u));

    append_extended_sprites(disc, result, animations);
    return result;
}

} // namespace

void bof3::importer::load_battle_party(const CatalogSource& disc, GameContent& content) {
    content.sprites = party_sprites(disc, &content.party_animations);
}

extern "C" bool engine_load_sprites(const char* source, std::vector<sim::RenderImage>* sprites, core::Str* error) {
    return bof3::importer::load_catalog(source, sprites, error,
                                        [](const CatalogSource& disc) { return party_sprites(disc, nullptr); });
}
