#include <bof3/content/retail/encounters.hpp>
#include <engine/base/bytes.hpp>

#include "area_sprites.hpp"

#include <algorithm>
#include <array>
#include <map>

namespace {

using namespace bof3::importer;
using namespace bof3::retail;
using sim::RenderImage;

using SpawnActors = std::array<Opt<u16>, 8>;

Opt<u16> actor_id(const EncounterBlock& block, usize local, const SpawnActors& spawns) {
    // At 0x16 ordinary opponents reference an actor in this area's script.
    const auto& enemy = block.enemies.at(local);
    const auto id = static_cast<u16>(enemy.unknown_15[1] | (u32{enemy.unknown_15[2]} << 8u));
    if (id != 0xffffu) return id;

    // Scripted fights store formation positions on the spawn rows. Read the
    // uncompressed encounter slots because leading 0xff gaps are significant.
    for (const auto& group : block.encounters) {
        if (group.rate) continue;
        for (usize i = 0; i < group.enemies.size(); ++i)
            if (group.enemies[i] == local && spawns[i]) return spawns[i];
    }
    // Both halves of the paired Ammonite use the same event handler and actor.
    for (const auto& group : block.encounters) {
        if (group.rate) continue;
        for (usize i = 0; i < group.enemies.size(); ++i) {
            const auto other = group.enemies[i];
            if (other != 255 && spawns[i] && block.enemies.at(other).unknown_81[3] == enemy.unknown_81[3])
                return spawns[i];
        }
    }
    return std::nullopt;
}

// AREA172 selects Teepo (actor 0x0b) and changes his sprite before the fight.
u16 dragon_lord(const EmiArchive& archive) {
    const auto module = entry(archive, usa_addresses.modules[6]);
    constexpr usize event = 0x28d4;
    if (core::read_be<u32>(module, event) != 0xa10bda52u || module.size() < event + 7 ||
        module[event + 4] != byte{0xcb})
        throw std::runtime_error("invalid Dragon Lord transformation");
    return core::load_be<u16>(module.data() + event + 5);
}

bof3::BattleClip myria_idle(const CatalogSource& disc, const AreaSprites& sprites) {
    const auto boss = read_archive(disc, "bin/boss/boss055.emi");
    const auto module = entry(boss, usa_addresses.modules[1]);
    // The setup routines load two actor IDs. The draw routine at BOSS055+0x1c64
    // indexes signed X/Y offsets by part at 0x800c34d4.
    if (module.size() < 0x1ce0) throw std::runtime_error("missing Myria layer table");
    const auto word = [&](usize at) { return core::load_le<u16>(module.data() + at); };
    const auto layer = [&](usize setup, usize slot, usize part) {
        const usize offset = 0x1cd4 + 4 * part;
        return SpriteLayer{word(setup), slot, static_cast<i16>(word(offset)), static_cast<i16>(word(offset + 2))};
    };
    const std::array layers{layer(0xf8c, 0, 0), layer(0x10ec, 0, 2), layer(0x10ec, 1, 1)};
    return sprites.layered_animation(layers);
}

void register_enemy_entry(const CatalogSource& disc, const AreaSprites& sprites, const Enemy& enemy, u16 actor,
                          usize area, bool variant, std::vector<RenderImage>& result, bof3::GameContent* content) {
    const u32 index = variant ? static_cast<u32>(result.size()) : enemy.id;
    if (index >= result.size()) result.resize(usize{index} + 1u);
    const usize ready = enemy.id == 1125u ? 1u : 0u;
    bof3::BattleClip idle;
    if (enemy.id == 181u) {
        idle = myria_idle(disc, sprites);
        result[index] = idle.frames.front();
    } else {
        result[index] = sprites.render(actor, ready);
    }
    if (!content) return;
    if (variant) {
        for (auto& unit : content->areas.at(area).units) {
            if (unit.id == enemy.id) unit.sprite_id = index;
        }
    }
    auto& animations = content->enemy_animations;
    if (index >= animations.size()) animations.resize(usize{index} + 1u);
    auto& action = animations[index];
    action.idle = idle.frames.empty() ? sprites.animation(actor, ready) : std::move(idle);
    if ((enemy.unknown_15[1] != 255u || enemy.id == 1125u) && sprites.available(actor, 2u)) {
        action.attack = sprites.animation(actor, 2u);
    }
}

void load_area_enemy_sprites(const CatalogSource& disc, const DiscFileEntry& file, ByteSpan executable, usize area,
                             std::map<u16, u16>& identities, std::vector<RenderImage>& result,
                             bof3::GameContent* content) {
    const auto archive = read_archive(disc, file.path);
    const auto block = parse_encounters(entry(archive, usa_addresses.encounters));
    const auto spawns = scripted_actors(archive, executable, area);
    Opt<AreaSprites> sprites;
    for (usize local = 0; local < block.enemies.size(); ++local) {
        const auto& enemy = block.enemies[local];
        if (!enemy.hp) continue;
        auto actor = enemy.id == 425u ? Opt<u16>{dragon_lord(archive)} : actor_id(block, local, spawns);
        if (!actor) continue;
        const auto [it, first] = identities.emplace(enemy.id, *actor);
        // Balio and Sunder share standing pixels but have different event scripts.
        const bool variant = it->second != *actor;
        if (!first && (!variant || !content)) continue;
        if (!sprites) sprites.emplace(archive);
        register_enemy_entry(disc, *sprites, enemy, *actor, area, variant, result, content);
    }
}

std::vector<RenderImage> enemy_sprites(const CatalogSource& disc, bof3::GameContent* content) {
    std::vector<RenderImage> result;
    auto files = disc.list_files(".emi");
    std::erase_if(files, [](const auto& file) { return !file.path.contains("/area"); });
    std::ranges::sort(files, {}, &DiscFileEntry::path);
    const auto executable = disc.read_file("slus_004.22");
    if (!executable) throw std::runtime_error(executable.error());
    if (content) {
        usize capacity = 0;
        for (const auto& map : content->areas) {
            for (const auto& unit : map.units) capacity = std::max(capacity, usize{unit.id} + 1u);
        }
        result.resize(capacity);
    }
    std::map<u16, u16> identities;
    for (usize area = 0; area < files.size(); ++area) {
        try {
            load_area_enemy_sprites(disc, files[area], *executable, area, identities, result, content);
        } catch (const std::exception& e) {
            throw std::runtime_error(files[area].path + ": " + e.what());
        }
    }
    if (result.empty()) throw std::runtime_error("missing enemy catalog");
    return result;
}

} // namespace

void bof3::importer::load_enemy_art(const CatalogSource& disc, GameContent& content) {
    content.enemies = enemy_sprites(disc, &content);
}

extern "C" bool engine_load_enemies(const char* source, std::vector<sim::RenderImage>* out, core::Str* error) {
    return bof3::importer::load_catalog(source, out, error,
                                        [](const CatalogSource& disc) { return enemy_sprites(disc, nullptr); });
}
