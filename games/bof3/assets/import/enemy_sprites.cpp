#include <bof3/assets/formats/encounters.hpp>
#include <bof3/assets/import/retail_tables.hpp>
#include <engine/core/bytes.hpp>

#include "area_sprites.hpp"
#include "catalog.hpp"
#include "field_routes.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <map>

namespace {

using namespace bof3::assets::import;
using namespace bof3::assets::formats;
using sim::RenderImage;

constexpr usize kMyriaMinModuleSize = 0x1ce0u;
constexpr usize kMyriaLayerTableOffset = 0x1cd4u;
constexpr usize kMyriaLayerStride = 4u;
constexpr usize kMyriaSetup0 = 0xf8cu;
constexpr usize kMyriaSetup1 = 0x10ecu;
constexpr u16 kMyriaEnemyId = 181u;

void RegisterEnemyEntry(const CatalogSource& disc, const AreaSprites& sprites, const EnemySpriteBinding& binding,
                        usize area, bool variant, std::vector<RenderImage>& result, bof3::GameContent* content) {
    const auto [enemy, actor, ready, can_attack] = binding;
    const u32 index = variant ? static_cast<u32>(result.size()) : enemy;
    if (index >= result.size()) result.resize(usize{index} + 1u);
    bof3::BattleClip idle;
    if (enemy == kMyriaEnemyId) {
        idle = LoadMyriaIdle(disc, sprites);
        result[index] = idle.frames.front();
    } else {
        result[index] = sprites.Render(actor, ready);
    }
    if (!content) return;
    if (variant && area < content->areas.size()) {
        for (auto& unit : content->areas[area].units) {
            if (unit.id == enemy) unit.sprite_id = index;
        }
    }
    auto& animations = content->enemy_animations;
    if (index >= animations.size()) animations.resize(usize{index} + 1u);
    auto& action = animations[index];
    action.idle = idle.frames.empty() ? sprites.Animation(actor, ready) : std::move(idle);
    if (can_attack && sprites.Available(actor, EnemySpriteBinding::kAttack)) {
        action.attack = sprites.Animation(actor, EnemySpriteBinding::kAttack);
    }
}

struct EnemyCatalogCollector {
    ByteSpan battle;
    ankerl::unordered_dense::set<u32> seen;
    std::vector<bof3::Enemy> catalog;
};

void LoadAreaEnemySprites(const CatalogSource& disc, const DiscFileEntry& file, ByteSpan executable, usize area,
                          std::map<u16, u16>& identities, std::vector<RenderImage>& result, bof3::GameContent* content,
                          EnemyCatalogCollector* collector) {
    const auto archive = ReadArchive(disc, file.path);
    const auto block = ParseEncounters(Entry(archive, kUsaAddresses.encounters));
    const auto bindings = ResolveEnemySprites(block, archive, executable, area);
    Opt<AreaSprites> sprites;
    for (usize local = 0; local < block.enemies.size(); ++local) {
        const auto& enemy = block.enemies[local];
        if (!enemy.hp) continue;
        if (collector && collector->seen.insert(enemy.id).second) {
            collector->catalog.push_back(DecodeEnemy(enemy, collector->battle));
        }
        const auto& binding = bindings[local];
        if (!binding) continue;
        const auto [it, first] = identities.emplace(enemy.id, binding->actor);
        // Balio and Sunder share standing pixels but have different event scripts.
        const bool variant = it->second != binding->actor;
        if (!first && (!variant || !content)) continue;
        if (!sprites) sprites.emplace(archive);
        RegisterEnemyEntry(disc, *sprites, *binding, area, variant, result, content);
    }
}

std::vector<RenderImage> EnemySprites(const CatalogSource& disc, bof3::GameContent* content,
                                      std::vector<bof3::Enemy>* out_catalog) {
    std::vector<RenderImage> result;
    auto files = disc.ListFiles(".emi");
    std::erase_if(files, [](const auto& file) { return !file.path.contains("/area"); });
    std::ranges::sort(files, {}, &DiscFileEntry::path);
    const auto executable = disc.ReadFile("slus_004.22");
    if (!executable) throw std::runtime_error(executable.error());
    Opt<EmiArchive> battle_archive;
    Opt<EnemyCatalogCollector> collector;
    if (out_catalog) {
        battle_archive.emplace(ReadArchive(disc, "bin/battle/battle.emi"));
        collector.emplace(EnemyCatalogCollector{Entry(*battle_archive, kUsaAddresses.modules[0]), {}, {}});
    }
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
            LoadAreaEnemySprites(disc, files[area], *executable, area, identities, result, content,
                                 collector ? &*collector : nullptr);
        } catch (const std::exception& e) {
            throw std::runtime_error(files[area].path + ": " + e.what());
        }
    }
    if (result.empty()) throw std::runtime_error("missing enemy catalog");
    if (out_catalog && collector) {
        std::ranges::sort(collector->catalog, {}, &bof3::Enemy::id);
        *out_catalog = std::move(collector->catalog);
    }
    return result;
}

} // namespace

bof3::BattleClip bof3::assets::import::LoadMyriaIdle(const CatalogSource& disc, const AreaSprites& sprites) {
    const auto boss = ReadArchive(disc, "bin/boss/boss055.emi");
    const auto module = Entry(boss, kUsaAddresses.modules[1]);
    // The setup routines load two actor IDs. The draw routine at BOSS055+0x1c64
    // indexes signed X/Y offsets by part at 0x800c34d4.
    if (module.size() < kMyriaMinModuleSize) throw std::runtime_error("missing Myria layer table");
    const auto word = [&](usize at) { return core::LoadLe<u16>(module.data() + at); };
    const auto layer = [&](usize setup, usize slot, usize part) {
        const usize offset = kMyriaLayerTableOffset + kMyriaLayerStride * part;
        return SpriteLayer{word(setup), slot, static_cast<i16>(word(offset)), static_cast<i16>(word(offset + 2))};
    };
    const std::array layers{layer(kMyriaSetup0, 0, 0), layer(kMyriaSetup1, 0, 2), layer(kMyriaSetup1, 1, 1)};
    return sprites.LayeredAnimation(layers);
}

void bof3::assets::import::LoadEnemyArt(const CatalogSource& disc, GameContent& content,
                                        std::vector<Enemy>* out_catalog) {
    content.enemies = EnemySprites(disc, &content, out_catalog);
}

extern "C" bool engine_load_enemies(const char* source, std::vector<sim::RenderImage>* out, core::Str* error) {
    return bof3::assets::import::LoadCatalog(
        source, out, error, [](const CatalogSource& disc) { return EnemySprites(disc, nullptr, nullptr); });
}
