#include <bof3/assets/formats/addresses.hpp>

#include "sprite_raster.hpp"

#include <array>
#include <stdexcept>

namespace {

using namespace bof3::assets::import;
using namespace bof3::assets::formats;
using bof3::BattleAnimation;
using bof3::BattleClip;
using sim::RenderImage;
using sprites::Animate;
using sprites::Composite;
using sprites::Movement;
using sprites::Pose;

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
constexpr usize kReadyRecordDefault = 4u;
constexpr usize kWalkFrameRight = 4u;
constexpr usize kMineWhelpFrameAlt = 3u;
constexpr usize kShopSlot = 7u;
constexpr usize kInnSlot = 8u;
constexpr u32 kTextureFileType = 3u;
constexpr u32 kByteBits = 8u;
constexpr u32 kByteMask = 0xFFu;
constexpr u32 kFallbackFrameTicks = 8u;

PackedSprite ReadPackedGroup(const CatalogSource& disc, StrView path) {
    const auto archive = ReadArchive(disc, path);
    return ParsePackedSprite(Entry(archive, kUsaAddresses.sprite_magic, 1u));
}

Opt<EmiArchive> TryReadFirstArchive(const CatalogSource& disc, Span<const StrView> paths) {
    for (const StrView path : paths) {
        try {
            return ReadArchive(disc, path);
        } catch (const std::exception& ignored) {
            // Try fallback candidate archive paths.
            (void)ignored;
        }
    }
    return std::nullopt;
}

RenderImage DecodeSectionBattle(const SpriteSection& section, usize idle_rec, usize attack_rec, bool mirror,
                                usize palette_index, const SpriteSheet* resident, BattleAnimation* out_anim) {
    const usize resolved_idle = idle_rec < section.records.size() ? idle_rec : 0u;
    const usize resolved_attack = attack_rec < section.records.size() ? attack_rec : resolved_idle;
    RenderImage img = Pose(section, resolved_idle, 0u, mirror, palette_index);
    if (out_anim) {
        out_anim->idle = Movement(section, resolved_idle, mirror, nullptr, palette_index);
        try {
            out_anim->attack = Movement(section, resolved_attack, mirror, resident, palette_index);
        } catch (const std::exception&) {
            out_anim->attack = out_anim->idle;
        }
    }
    return img;
}

void AppendSafe(std::vector<RenderImage>& result, std::vector<BattleAnimation>* animations, const auto& load_fn) {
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

void AssignPartyGroup(const CatalogSource& disc, std::vector<RenderImage>& result,
                      std::vector<BattleAnimation>* animations, const Str& suffix,
                      std::array<Opt<usize>, sprites::kPartyGroupSize> positions) {
    // Right-facing battle stances in party order. Momo and Garr use different records.
    constexpr std::array<usize, 7> kReadyRecords{4u, 4u, 4u, 4u, 8u, 4u, 5u};
    const auto packed = ReadPackedGroup(disc, "bin/plchar/pl" + suffix);
    const auto combat = ReadPackedGroup(disc, "bin/bplchar/bpld" + suffix);
    const auto parts = packed.Sprite().Sections();
    const auto poses = combat.Sprite().Sections();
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
            result[slot] = Pose(parts[i], kStandRecord, 0u);
            result[kFieldStride + slot] = Pose(parts[i], walk, 2u, reverse);
            result[2u * kFieldStride + slot] = Pose(parts[i], walk, kWalkFrameRight, reverse);
            result[kBattleBase + slot] = Pose(poses[i], kReadyRecords.at(slot), 0u);
            if (animations) {
                auto& action = animations->at(kBattleBase + slot);
                action.idle = Movement(poses[i], kReadyRecords.at(slot));
                action.attack = Movement(poses[i], kAttackRecord);
            }
        } catch (const std::exception& e) {
            throw std::runtime_error(suffix + " section " + std::to_string(i) + ": " + e.what());
        }
    }
}

RenderImage LoadDragonPose(const CatalogSource& disc, std::vector<RenderImage>& result,
                           std::vector<BattleAnimation>* animations, const Str& path, bool mirror,
                           Opt<SpriteData>* out_sprite = nullptr) {
    const auto archive = ReadArchive(disc, path);
    auto data = ParseSprite(Entry(archive, kUsaAddresses.sprites.front()));
    if (data.Sections().size() != 1u) throw std::runtime_error("invalid dragon sprite " + path);
    const auto& part = data.Sections().front();
    if (animations) {
        auto& action = animations->at(result.size());
        action.idle = Movement(part, 0u, mirror);
        // DRG04 uploads 208 rows. Three 16x8 eye cells at (224,208),
        // (224,216) and (240,208) remain resident from its 224-row idle sheet.
        const bool use_resident = result.size() == kDragonBase + kResidentEyeDragonForm;
        const auto* resident = use_resident ? &part.sheets.at(part.records.at(0).sheet) : nullptr;
        action.attack = Movement(part, kAttackRecord, mirror, resident);
    }
    RenderImage pose = Pose(part, 0u, 0u, mirror);
    if (out_sprite) out_sprite->emplace(std::move(data));
    return pose;
}

void SelectKaiserClips(const ScriptSection& section, const SpriteAnimation*& idle_clip,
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

RenderImage LoadKaiserDragon(const CatalogSource& disc, BattleAnimation* anim) {
    constexpr std::array<StrView, sprites::kPartyGroupSize> kPaths{"bin/bmagic/kaizar_d.emi", "bin/bmagic/kaizar_n.emi",
                                                                   "bin/bmagic/kaizar_f.emi"};
    const auto archive = TryReadFirstArchive(disc, kPaths);
    if (!archive) throw std::runtime_error("missing Kaiser Dragon archive");
    const auto script = ParseScript(Entry(*archive, kUsaAddresses.sprite_magic, 0u));
    const auto tex = ParseTexture(kKaiserUploadAddr, Entry(*archive, kKaiserUploadAddr, kTextureFileType));
    const auto pal = ParsePalette(kKaiserPaletteAddr, Entry(*archive, kKaiserPaletteAddr, 0u));
    if (script.Sections().empty()) throw std::runtime_error("empty Kaiser Dragon script");
    const auto sample = [&](u32 x, u32 y) -> u32 {
        const u32 col = x / 2u;
        if (y >= tex.image.height || col >= tex.image.width) return 0u;
        const u32 word = tex.image.words[usize{y} * tex.image.width + col];
        const u32 index = (word >> ((x & 1u) * kByteBits)) & kByteMask;
        return index < pal.colors.size() ? u32{pal.colors[index]} : 0u;
    };
    const SpriteAnimation* idle_clip = nullptr;
    const SpriteAnimation* attack_clip = nullptr;
    SelectKaiserClips(script.Sections().front(), idle_clip, attack_clip);
    if (!idle_clip) throw std::runtime_error("missing Kaiser Dragon frames");
    RenderImage img = Composite(idle_clip->frames.front(), false, sample);
    if (anim) {
        const auto build_clip = [&](const SpriteAnimation& src) {
            try {
                return Animate(src, false, sample);
            } catch (const std::exception&) {
                BattleClip fallback;
                fallback.frames.push_back(Composite(src.frames.front(), false, sample));
                fallback.steps.push_back({kFallbackFrameTicks, 0u});
                return fallback;
            }
        };
        anim->idle = build_clip(*idle_clip);
        anim->attack = attack_clip ? build_clip(*attack_clip) : anim->idle;
    }
    return img;
}

void AppendExtendedSprites(const CatalogSource& disc, Span<const Opt<SpriteData>> dragon_sprites,
                           std::vector<RenderImage>& result, std::vector<BattleAnimation>* animations) {
    // Slot 50: Pajama Ryu battle stance (character 9 in bpld349.emi section 2).
    AppendSafe(result, animations, [&](BattleAnimation* anim) {
        const auto battle_cabin = ReadPackedGroup(disc, "bin/bplchar/bpld349.emi");
        const auto battle_sections = battle_cabin.Sprite().Sections();
        if (battle_sections.size() <= 2u) throw std::runtime_error("missing pajama battle section");
        return DecodeSectionBattle(battle_sections[2], kReadyRecordDefault, kAttackRecord, false, 0u, nullptr, anim);
    });
    // Slots 51..52: Adult Ryu (char 7) and Adult Nina (char 8) from bpld278.emi.
    Opt<PackedSprite> adult_group;
    try {
        adult_group.emplace(ReadPackedGroup(disc, "bin/bplchar/bpld278.emi"));
    } catch (const std::exception&) {
        adult_group.reset();
    }
    for (const usize section_idx : {usize{1}, usize{2}}) {
        AppendSafe(result, animations, [&](BattleAnimation* anim) {
            if (!adult_group || adult_group->Sprite().Sections().size() <= section_idx) {
                throw std::runtime_error("missing adult party battle archive");
            }
            return DecodeSectionBattle(adult_group->Sprite().Sections()[section_idx], kReadyRecordDefault,
                                       kAttackRecord, false, 0u, nullptr, anim);
        });
    }
    // Slot 53: Kaiser Dragon battle sprite.
    AppendSafe(result, animations, [&](BattleAnimation* anim) { return LoadKaiserDragon(disc, anim); });
    // Slot 54: Rei Weretiger battle sprite.
    AppendSafe(result, animations, [&](BattleAnimation* anim) {
        constexpr std::array<StrView, 2> kPaths{"bin/bplchar/rtd00.emi", "bin/bplchar/rtd01.emi"};
        const auto archive = TryReadFirstArchive(disc, kPaths);
        if (!archive) throw std::runtime_error("missing Weretiger battle archive");
        const auto data = ParseSprite(Entry(*archive, kUsaAddresses.sprites.front()));
        if (data.Sections().empty()) throw std::runtime_error("invalid Weretiger sprite");
        return DecodeSectionBattle(data.Sections().front(), kReadyRecordDefault, kAttackRecord, false, 0u, nullptr,
                                   anim);
    });
    // Slots 55..63: Alternate elemental/paired dragon palettes for drg00..drg08 (palette row 1).
    for (u32 form = 0; form < kDragonFormCount; ++form) {
        AppendSafe(result, animations, [&, form](BattleAnimation* anim) {
            const Str path = "bin/bplchar/drg0" + std::to_string(form) + "_00.emi";
            if (form >= dragon_sprites.size() || !dragon_sprites[form]) {
                throw std::runtime_error("missing dragon sprite " + path);
            }
            const auto& data = *dragon_sprites[form];
            if (data.Sections().size() != 1u) throw std::runtime_error("invalid dragon sprite " + path);
            const auto& part = data.Sections().front();
            const usize alt_palette = part.palettes.size() > 1u ? 1u : 0u;
            const auto* resident = form == kResidentEyeDragonForm ? &part.sheets.at(part.records.at(0).sheet) : nullptr;
            return DecodeSectionBattle(part, 0u, kAttackRecord, form == kMirroredDragonForm, alt_palette, resident,
                                       anim);
        });
    }
}

std::vector<RenderImage> PartySprites(const CatalogSource& disc, std::vector<BattleAnimation>* animations) {
    // Records 6 and 14 face left. Use the same orientation for standing and walking.
    std::vector<RenderImage> result(kDragonBase);
    result.reserve(kTotalSlots);
    if (animations) animations->resize(kTotalSlots);
    AssignPartyGroup(disc, result, animations, "012.emi", {sprites::kSlotRyu, sprites::kSlotNina, sprites::kSlotGarr});
    AssignPartyGroup(disc, result, animations, "034.emi", {std::nullopt, sprites::kSlotTeepo, sprites::kSlotRei});
    AssignPartyGroup(disc, result, animations, "567.emi", {sprites::kSlotMomo, sprites::kSlotPeco, std::nullopt});
    // The first area000 shop and inn are actor IDs 0x1ff and 0x1fe in the service table.
    const AreaSprites actors(ReadArchive(disc, "bin/world00/area000.emi"));
    result.at(kShopSlot) = actors.Render(kShopActorId, 1u, true);
    result.at(kInnSlot) = actors.Render(kInnActorId, 1u, true);

    std::array<Opt<SpriteData>, kDragonFormCount> dragon_sprites;
    for (u32 form = 0; form < kDragonFormCount; ++form) {
        const Str path = "bin/bplchar/drg0" + std::to_string(form) + "_00.emi";
        result.push_back(
            LoadDragonPose(disc, result, animations, path, form == kMirroredDragonForm, &dragon_sprites[form]));
    }
    // The Dauna Mine Whelp has separate field and combat drawings.
    const AreaSprites mine(ReadArchive(disc, "bin/world00/area002.emi"));
    result.push_back(mine.Render(kMineWhelpActorId));
    result.push_back(mine.Render(kMineWhelpActorId, 1u, false, 0u));
    result.push_back(mine.Render(kMineWhelpActorId, 1u, false, kMineWhelpFrameAlt));
    result.push_back(LoadDragonPose(disc, result, animations, "bin/bplchar/papyd00.emi", false));

    // Opening cabin sequence loads Teepo, Rei, and Ryu in pajamas (character 9).
    const auto cabin = ReadPackedGroup(disc, "bin/plchar/pl349.emi");
    const auto sections = cabin.Sprite().Sections();
    if (sections.size() != sprites::kPartyGroupSize) throw std::runtime_error("invalid cabin sprite group");
    const auto& pajamas = sections[2];
    result.push_back(Pose(pajamas, kStandRecord, 0u));
    result.push_back(Pose(pajamas, kWalkRecordDefault, 2u));
    result.push_back(Pose(pajamas, kWalkRecordDefault, kWalkFrameRight));

    AppendExtendedSprites(disc, dragon_sprites, result, animations);
    // Back-facing standing and walking poses for the 7 playable party slots (slots 64..84).
    // Preserves slots 0..63 untouched for existing contracts and cooked content compatibility.
    constexpr usize kBackPartySlotCount = 7u;
    constexpr usize kBackWalkFrame1Offset = kBackPartySlotCount;
    constexpr usize kBackWalkFrame2Offset = kBackPartySlotCount * 2u;
    constexpr usize kBackTotalSlotCount = kBackPartySlotCount * 3u;
    result.resize(kTotalSlots);
    if (animations && animations->size() < kTotalSlots) animations->resize(kTotalSlots);
    const auto append_back_group = [&](const Str& suffix, std::array<Opt<usize>, sprites::kPartyGroupSize> positions) {
        constexpr usize kBackStandRecord = 0u;
        constexpr usize kBackWalkRecord = 8u;
        const auto packed = ReadPackedGroup(disc, "bin/plchar/pl" + suffix);
        const auto parts = packed.Sprite().Sections();
        if (parts.size() != positions.size()) return;
        for (usize i = 0u; i < parts.size(); ++i) {
            if (!positions[i]) continue;
            const usize slot = *positions[i];
            if (slot >= sprites::kSlotGarr + 1u) continue;
            const usize walk_rec = parts[i].records.size() > kBackWalkRecord ? kBackWalkRecord : kBackStandRecord;
            const auto safe_pose = [&](usize rec, usize frame) -> RenderImage {
                try {
                    return Pose(parts[i], rec, frame, false);
                } catch (const std::exception&) {
                    return result[slot];
                }
            };
            result[kTotalSlots + slot] = safe_pose(kBackStandRecord, 0u);
            result[kTotalSlots + kBackWalkFrame1Offset + slot] = safe_pose(walk_rec, 2u);
            result[kTotalSlots + kBackWalkFrame2Offset + slot] = safe_pose(walk_rec, kWalkFrameRight);
        }
    };
    result.resize(kTotalSlots + kBackTotalSlotCount);
    if (animations) animations->resize(kTotalSlots + kBackTotalSlotCount);
    try {
        append_back_group("012.emi", {sprites::kSlotRyu, sprites::kSlotNina, sprites::kSlotGarr});
        append_back_group("034.emi", {std::nullopt, sprites::kSlotTeepo, sprites::kSlotRei});
        append_back_group("567.emi", {sprites::kSlotMomo, sprites::kSlotPeco, std::nullopt});
    } catch (const std::exception& ignored) {
        // Fallback: keep front poses if back group archive is unavailable.
        (void)ignored;
    }
    return result;
}

} // namespace

void bof3::assets::import::LoadBattleParty(const CatalogSource& disc, GameContent& content) {
    content.sprites = PartySprites(disc, &content.party_animations);
}

extern "C" bool engine_load_sprites(const char* source, std::vector<sim::RenderImage>* sprites, core::Str* error) {
    return bof3::assets::import::LoadCatalog(source, sprites, error,
                                             [](const CatalogSource& disc) { return PartySprites(disc, nullptr); });
}
