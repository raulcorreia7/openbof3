#include <content/retail/addresses.hpp>
#include <foundation/base/bytes.hpp>

#include "area_sprites.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <charconv>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace bof3::legacy {
namespace {

constexpr u64 kMode2SectorSize = 2352u;
constexpr u64 kMode2DataOffset = 24u;
constexpr usize kIsoSectorDataSize = 2048u;
constexpr usize kMaxEmiEntries = 127u;

[[nodiscard]] bool read_emi_entry_count(std::ifstream& bin_in, u32 lba, u32& out_count) {
    std::array<byte, kIsoSectorDataSize> sector{};
    const u64 offset = static_cast<u64>(lba) * kMode2SectorSize + kMode2DataOffset;
    bin_in.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    if (!bin_in) return false;
    bin_in.read(reinterpret_cast<char*>(sector.data()), static_cast<std::streamsize>(sector.size()));
    if (!std::cmp_equal(bin_in.gcount(), sector.size())) return false;
    if (std::memcmp(sector.data() + 8u, "MATH_TBL", 8u) != 0) return false;
    const u32 count = foundation::base::load_le<u32>(sector.data());
    if (count == 0u || count > kMaxEmiEntries) return false;
    out_count = count;
    return true;
}

[[nodiscard]] Opt<u32> parse_trailing_number(StrView stem, StrView prefix) {
    if (!stem.starts_with(prefix) || stem.size() <= prefix.size()) return std::nullopt;
    const StrView digits = stem.substr(prefix.size());
    u32 value = 0u;
    const auto res = std::from_chars(digits.data(), digits.data() + digits.size(), value);
    if (res.ec != std::errc{} || res.ptr != digits.data() + digits.size()) return std::nullopt;
    return value;
}

[[nodiscard]] u32 boss_hp_phase_threshold(u32 boss_id) noexcept {
    switch (boss_id) {
    case 2u: // Nue flees/transitions at 25% HP.
        return 25u;
    case 28u: // Stallion
    case 34u: // Elder
    case 54u: // Dragon Lord
        return 30u;
    default:
        return 50u;
    }
}

void assign_spell_visual_profile(const Ability& ability, u32 entry_count, SpellEffectRecord& out) noexcept {
    const u8 elem = static_cast<u8>(ability.elements & 0xFFu);
    const bool death = (ability.ability_flags & 1u) != 0u;
    const bool physical = (ability.ability_flags & 8u) != 0u;
    const u32 kind = ability.type & 3u; // 0=heal, 1=assist, 2=attack, 3=skill

    out.element = elem;
    out.targets_all = (ability.flags & 0x10u) != 0u;

    // PSX ABR blend mode: 0 = 50/50 average, 1 = additive glow, 2 = subtractive shadow.
    if (death) {
        out.blend_mode = 2u;
        out.color = {0.58f, 0.14f, 0.24f, 0.92f};
    } else if ((elem & (1u << 0)) != 0u) { // Fire
        out.blend_mode = 1u;
        out.color = {1.0f, 0.38f, 0.12f, 0.90f};
    } else if ((elem & (1u << 1)) != 0u) { // Frost
        out.blend_mode = 1u;
        out.color = {0.35f, 0.80f, 1.0f, 0.88f};
    } else if ((elem & (1u << 2)) != 0u) { // Electric
        out.blend_mode = 1u;
        out.color = {1.0f, 0.92f, 0.25f, 0.92f};
    } else if ((elem & (1u << 3)) != 0u) { // Earth
        out.blend_mode = 0u;
        out.color = {0.80f, 0.56f, 0.24f, 0.88f};
    } else if ((elem & (1u << 4)) != 0u) { // Wind
        out.blend_mode = 1u;
        out.color = {0.38f, 0.94f, 0.56f, 0.85f};
    } else if ((elem & (1u << 5)) != 0u) { // Holy
        out.blend_mode = 1u;
        out.color = {1.0f, 0.96f, 0.72f, 0.94f};
    } else if ((elem & (1u << 6)) != 0u) { // Psionic
        out.blend_mode = 1u;
        out.color = {0.76f, 0.38f, 1.0f, 0.88f};
    } else if ((elem & (1u << 7)) != 0u) { // Status
        out.blend_mode = 2u;
        out.color = {0.64f, 0.92f, 0.32f, 0.85f};
    } else if (kind == 0u) { // Heal
        out.blend_mode = 1u;
        out.color = {0.35f, 1.0f, 0.68f, 0.86f};
    } else if (kind == 1u) { // Assist
        out.blend_mode = 1u;
        out.color = {0.48f, 0.76f, 1.0f, 0.84f};
    } else {
        out.blend_mode = physical ? 0u : 1u;
        out.color = {1.0f, 0.85f, 0.35f, 0.85f};
    }

    f32 duration = 0.45f;
    if (out.targets_all) duration += 0.15f;
    if (entry_count >= 3u) duration += 0.10f;
    if (ability.power >= 80u) duration += 0.15f;
    out.duration = duration;
}

} // namespace

void load_boss_overlays(const DiscCueReader& disc, GameContent& content) {
    content.boss_overlays.clear();
    if (!disc.is_open()) return;

    std::ifstream bin_in(disc.bin_path(), std::ios::binary);
    if (!bin_in) throw std::runtime_error("cannot open disc bin for boss overlay scan");

    // Map each boss archive LBA to its first retail scripted-encounter index from GAME.EMI + SLUS_004.22.
    ankerl::unordered_dense::map<u32, u32> lba_to_special;
    try {
        const auto exe = disc.read_file("slus_004.22");
        const auto game_emi = read_archive(disc, "bin/etc/game.emi");
        const auto game = entry(game_emi, content::retail::usa_addresses.game);
        constexpr usize kSectorsTable = 0xec444u;
        constexpr usize kEncountersTable = 0x37f8cu;
        constexpr usize kPackagesTable = 0x3806cu;
        if (exe && exe->size() > kSectorsTable + 480u * 4u && game.size() >= kPackagesTable + 42u * 2u) {
            for (u32 enc = 0u; enc < 56u; ++enc) {
                const usize row_off = kEncountersTable + usize{enc} * 4u;
                const u32 slot = std::to_integer<u32>(game[row_off + 3u]);
                if (slot >= 42u) continue;
                const u16 file_id = foundation::base::load_le<u16>(game.data() + kPackagesTable + usize{slot} * 2u);
                if (file_id == 0xFFFFu || kSectorsTable + usize{file_id} * 4u + 4u > exe->size()) continue;
                const u32 lba = foundation::base::load_le<u32>(exe->data() + kSectorsTable + usize{file_id} * 4u);
                lba_to_special.try_emplace(lba, enc);
            }
        }
    } catch (const std::exception&) {
        lba_to_special.clear();
    }

    auto files = disc.list_files(".emi");
    std::erase_if(files, [](const DiscFileEntry& f) { return !f.path.starts_with("bin/boss/"); });
    std::ranges::sort(files, {}, &DiscFileEntry::path);

    content.boss_overlays.reserve(files.size());
    for (const auto& f : files) {
        u32 entry_count = 0u;
        if (!read_emi_entry_count(bin_in, f.lba, entry_count)) continue;
        const Str stem = std::filesystem::path(f.path).stem().string();
        const u32 id = parse_trailing_number(stem, "boss").value_or(static_cast<u32>(content.boss_overlays.size() + 1));
        u32 special_id = id;
        if (const auto it = lba_to_special.find(f.lba); it != lba_to_special.end() && it->second != 0u) {
            special_id = it->second;
        }
        content.boss_overlays.push_back(BossOverlayRecord{
            .id = id,
            .file = f.path,
            .entry_count = entry_count,
            .special_id = special_id,
            .hp_phase_pct = boss_hp_phase_threshold(id),
        });
    }
}

void load_spell_effects(const DiscCueReader& disc, GameContent& content) {
    content.spell_effects.clear();
    if (!disc.is_open()) return;

    std::ifstream bin_in(disc.bin_path(), std::ios::binary);
    if (!bin_in) throw std::runtime_error("cannot open disc bin for spell effect scan");

    auto files = disc.list_files(".emi");
    std::erase_if(files, [](const DiscFileEntry& f) { return !f.path.starts_with("bin/bmagic/"); });
    std::ranges::sort(files, {}, &DiscFileEntry::path);

    content.spell_effects.reserve(files.size());
    for (const auto& f : files) {
        u32 entry_count = 0u;
        if (!read_emi_entry_count(bin_in, f.lba, entry_count)) continue;
        const Str stem = std::filesystem::path(f.path).stem().string();
        SpellEffectRecord rec{};
        rec.file = f.path;
        rec.entry_count = entry_count;

        if (const auto magic_id = parse_trailing_number(stem, "magic")) {
            rec.id = *magic_id;
            if (rec.id < content.abilities.size()) {
                assign_spell_visual_profile(content.abilities[rec.id], entry_count, rec);
            }
        } else if (stem == "kaizar_d") {
            rec.id = 228u;
            rec.element = 0x21u;
            rec.blend_mode = 1u;
            rec.color = {0.92f, 0.22f, 0.24f, 0.95f};
            rec.duration = 0.85f;
            rec.targets_all = true;
        } else if (stem == "kaizar_f") {
            rec.id = 229u;
            rec.element = 0x21u;
            rec.blend_mode = 1u;
            rec.color = {0.74f, 0.80f, 0.88f, 0.90f};
            rec.duration = 0.85f;
            rec.targets_all = true;
        } else if (stem == "kaizar_n") {
            rec.id = 230u;
            rec.element = 0x21u;
            rec.blend_mode = 1u;
            rec.color = {1.0f, 0.92f, 0.45f, 0.95f};
            rec.duration = 0.85f;
            rec.targets_all = true;
        } else {
            rec.id = static_cast<u32>(content.spell_effects.size() + 231u);
        }
        content.spell_effects.push_back(std::move(rec));
    }
}

} // namespace bof3::legacy

extern "C" bool engine_load_content(const char* source, engine::sim::ContentPackage* package,
                                    engine::core::Str* error) {
    if (!source || !package) return false;
    if (error) error->clear();
    try {
        bof3::legacy::DiscCueReader disc;
        if (const auto ok = disc.open(source); !ok) throw std::runtime_error(ok.error());
        auto data = std::make_shared<bof3::GameContent>();
        data->areas = bof3::legacy::load_areas(disc);
        data->items = bof3::legacy::load_items(disc);
        data->art = bof3::legacy::load_art_catalog(disc);
        data->abilities = bof3::legacy::load_abilities(disc);
        data->stores = bof3::legacy::load_stores(disc);
        bof3::legacy::lower_party_catalog(disc, data->catalog);
        bof3::legacy::load_battle_party(disc, *data);
        bof3::legacy::load_enemy_art(disc, *data);
        bof3::legacy::load_scores(disc, *data);
        bof3::legacy::load_boss_overlays(disc, *data);
        bof3::legacy::load_spell_effects(disc, *data);
        bof3::legacy::load_system_messages(disc, *data);
        bof3::legacy::load_campaign(disc, data->campaign);
        bof3::legacy::load_world_map(disc, data->world_map);
        *package = {bof3::GameContent::schema, std::move(data)};
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}
