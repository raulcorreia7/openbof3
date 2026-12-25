#include <bof3/assets/formats/encounters.hpp>
#include <bof3/assets/import/retail_tables.hpp>
#include <engine/core/bytes.hpp>

#include "area_sprites.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <map>

namespace {

using namespace bof3::assets::import;
using namespace bof3::assets::formats;
using sim::RenderImage;

using SpawnActors = std::array<Opt<u16>, kMaxScriptedActors>;

constexpr u32 kByteBits = 8u;
constexpr u16 kNoActorId = 0xffffu;
constexpr u8 kEmptySlot = 255u;
constexpr usize kScriptFlagOffset = 3u;
constexpr u32 kDragonLordEventOffset = 0x28d4u;
constexpr u32 kDragonLordSignature = 0xa10bda52u;
constexpr byte kDragonLordOpcode{0xcb};
constexpr usize kDragonLordMinExtra = 7u;
constexpr usize kDragonLordOpcodeOffset = 4u;
constexpr usize kDragonLordActorOffset = 5u;
constexpr usize kMyriaMinModuleSize = 0x1ce0u;
constexpr usize kMyriaLayerTableOffset = 0x1cd4u;
constexpr usize kMyriaLayerStride = 4u;
constexpr usize kMyriaSetup0 = 0xf8cu;
constexpr usize kMyriaSetup1 = 0x10ecu;
constexpr u16 kVariantReadyEnemyId = 1125u;
constexpr u16 kMyriaEnemyId = 181u;
constexpr u16 kDragonLordEnemyId = 425u;

Opt<u16> ActorId(const EncounterBlock& block, usize local, const SpawnActors& spawns) {
    // At 0x16 ordinary opponents reference an actor in this area's script.
    const auto& enemy = block.enemies.at(local);
    const auto id = static_cast<u16>(enemy.unknown_15[1] | (u32{enemy.unknown_15[2]} << kByteBits));
    if (id != kNoActorId) return id;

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
            if (other != kEmptySlot && spawns[i] &&
                block.enemies.at(other).unknown_81[kScriptFlagOffset] == enemy.unknown_81[kScriptFlagOffset])
                return spawns[i];
        }
    }
    return std::nullopt;
}

// AREA172 selects Teepo (actor 0x0b) and changes his sprite before the fight.
u16 DragonLord(const EmiArchive& archive) {
    const auto module = Entry(archive, kUsaAddresses.modules[6]);
    if (core::ReadBe<u32>(module, kDragonLordEventOffset) != kDragonLordSignature ||
        module.size() < kDragonLordEventOffset + kDragonLordMinExtra ||
        module[kDragonLordEventOffset + kDragonLordOpcodeOffset] != kDragonLordOpcode)
        throw std::runtime_error("invalid Dragon Lord transformation");
    return core::LoadBe<u16>(module.data() + kDragonLordEventOffset + kDragonLordActorOffset);
}

bof3::BattleClip MyriaIdle(const CatalogSource& disc, const AreaSprites& sprites) {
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

void RegisterEnemyEntry(const CatalogSource& disc, const AreaSprites& sprites, const Enemy& enemy, u16 actor,
                        usize area, bool variant, std::vector<RenderImage>& result, bof3::GameContent* content) {
    const u32 index = variant ? static_cast<u32>(result.size()) : enemy.id;
    if (index >= result.size()) result.resize(usize{index} + 1u);
    const usize ready = enemy.id == kVariantReadyEnemyId ? 1u : 0u;
    bof3::BattleClip idle;
    if (enemy.id == kMyriaEnemyId) {
        idle = MyriaIdle(disc, sprites);
        result[index] = idle.frames.front();
    } else {
        result[index] = sprites.Render(actor, ready);
    }
    if (!content) return;
    if (variant && area < content->areas.size()) {
        for (auto& unit : content->areas[area].units) {
            if (unit.id == enemy.id) unit.sprite_id = index;
        }
    }
    auto& animations = content->enemy_animations;
    if (index >= animations.size()) animations.resize(usize{index} + 1u);
    auto& action = animations[index];
    action.idle = idle.frames.empty() ? sprites.Animation(actor, ready) : std::move(idle);
    if ((enemy.unknown_15[1] != kEmptySlot || enemy.id == kVariantReadyEnemyId) && sprites.Available(actor, 2u)) {
        action.attack = sprites.Animation(actor, 2u);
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
    const auto spawns = ScriptedActors(archive, executable, area);
    Opt<AreaSprites> sprites;
    for (usize local = 0; local < block.enemies.size(); ++local) {
        const auto& enemy = block.enemies[local];
        if (!enemy.hp) continue;
        if (collector && collector->seen.insert(enemy.id).second) {
            collector->catalog.push_back(DecodeEnemy(enemy, collector->battle));
        }
        auto actor = enemy.id == kDragonLordEnemyId ? Opt<u16>{DragonLord(archive)} : ActorId(block, local, spawns);
        if (!actor) continue;
        const auto [it, first] = identities.emplace(enemy.id, *actor);
        // Balio and Sunder share standing pixels but have different event scripts.
        const bool variant = it->second != *actor;
        if (!first && (!variant || !content)) continue;
        if (!sprites) sprites.emplace(archive);
        RegisterEnemyEntry(disc, *sprites, enemy, *actor, area, variant, result, content);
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

void bof3::assets::import::LoadEnemyArt(const CatalogSource& disc, GameContent& content,
                                        std::vector<Enemy>* out_catalog) {
    content.enemies = EnemySprites(disc, &content, out_catalog);
}

extern "C" bool engine_load_enemies(const char* source, std::vector<sim::RenderImage>* out, core::Str* error) {
    return bof3::assets::import::LoadCatalog(
        source, out, error, [](const CatalogSource& disc) { return EnemySprites(disc, nullptr, nullptr); });
}
