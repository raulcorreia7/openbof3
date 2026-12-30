#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/encounters.hpp>
#include <bof3/assets/import/disc_mount.hpp>
#include <engine/core/bytes.hpp>
#include <engine/platform/fs/directory_mount.hpp>
#include <engine/platform/zip/file_mount.hpp>

#include "area_sprites.hpp"
#include "catalog.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <filesystem>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace bof3::assets::import {

struct ResolvedMediaIds {
    std::vector<u32> score_media_ids;
    std::vector<u32> battle_media_ids;
    std::vector<u32> xa_media_ids;
};

ResolvedMediaIds ResolveMediaCatalogIds(const DiscSource& disc, Span<const Str> scores,
                                        Span<const Str> battle_packages);

namespace {

constexpr usize kRemoteEnemyPreallocSlots = 1200u;
constexpr usize kRemoteEnemyCatalogReserve = 512u;
constexpr u32 kByteBits = 8u;
constexpr u16 kNoActorId = 0xffffu;
constexpr u8 kEmptySlot = 255u;
constexpr usize kScriptFlagOffset = 3u;
constexpr u16 kVariantReadyEnemyId = 1125u;
constexpr u16 kMyriaEnemyId = 181u;
constexpr u16 kDragonLordEnemyId = 425u;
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

io::Vfs OverlayFiles(Span<const Str> paths) {
    io::Vfs files;
    for (const auto& path : paths) {
        auto layer = std::filesystem::is_directory(path)
                         ? platform::MakeDirectoryMount(path)
                         : platform::MakeZipMount(path, platform::ZipLimits::Unlimited());
        if (!layer) throw std::runtime_error("cannot mount " + path);
        const auto root = (*layer)->Stat("emi");
        if (!root || !root->directory) throw std::runtime_error("expected emi/ in " + path);
        files.Add(std::move(*layer));
    }
    return files;
}

Opt<u16> ResolveRemoteEnemyActorId(const bof3::assets::formats::EncounterBlock& block, usize local,
                                   const std::array<Opt<u16>, kMaxScriptedActors>& spawns) {
    const auto& enemy = block.enemies.at(local);
    const auto id = static_cast<u16>(enemy.unknown_15[1] | (u32{enemy.unknown_15[2]} << kByteBits));
    if (id != kNoActorId) return id;
    for (const auto& group : block.encounters) {
        if (group.rate) continue;
        for (usize i = 0u; i < group.enemies.size(); ++i) {
            if (group.enemies[i] == local && spawns[i]) return spawns[i];
        }
    }
    for (const auto& group : block.encounters) {
        if (group.rate) continue;
        for (usize i = 0u; i < group.enemies.size(); ++i) {
            const auto other = group.enemies[i];
            if (other != kEmptySlot && spawns[i] &&
                block.enemies.at(other).unknown_81[kScriptFlagOffset] == enemy.unknown_81[kScriptFlagOffset]) {
                return spawns[i];
            }
        }
    }
    return std::nullopt;
}

Opt<u16> TryResolveDragonLordActor(const bof3::assets::formats::EmiArchive& archive) {
    const auto module = FindEntry(archive, bof3::assets::formats::kUsaAddresses.modules[6]);
    if (module.size() < kDragonLordEventOffset + kDragonLordMinExtra) return std::nullopt;
    if (core::ReadBe<u32>(module, kDragonLordEventOffset) != kDragonLordSignature ||
        module[kDragonLordEventOffset + kDragonLordOpcodeOffset] != kDragonLordOpcode) {
        return std::nullopt;
    }
    return core::LoadBe<u16>(module.data() + kDragonLordEventOffset + kDragonLordActorOffset);
}

Opt<bof3::BattleClip> TryBuildMyriaIdle(const CatalogSource& disc, const AreaSprites& sprites) {
    try {
        const auto boss = ReadArchive(disc, "bin/boss/boss055.emi");
        const auto module = Entry(boss, bof3::assets::formats::kUsaAddresses.modules[1]);
        if (module.size() < kMyriaMinModuleSize) return std::nullopt;
        const auto word = [&](usize at) { return core::LoadLe<u16>(module.data() + at); };
        const auto layer = [&](usize setup, usize slot, usize part) {
            const usize offset = kMyriaLayerTableOffset + kMyriaLayerStride * part;
            return SpriteLayer{word(setup), slot, static_cast<i16>(word(offset)), static_cast<i16>(word(offset + 2))};
        };
        const std::array layers{layer(kMyriaSetup0, 0u, 0u), layer(kMyriaSetup1, 0u, 2u), layer(kMyriaSetup1, 1u, 1u)};
        return sprites.LayeredAnimation(layers);
    } catch (...) {
        return std::nullopt;
    }
}

// Wraps the lazy area decoder in remote --disc-url mode so each visited area lazily hydrates
// enemy sprites, battle animations, and enemy_catalog entries from the already-fetched area EMI
// with zero full-CD startup scans.
struct RemoteLazyEnemyLoader {
    bof3::GameContent* owner = nullptr;
    bof3::AreaDecodeFn inner_fn = nullptr;
    void* inner_ctx = nullptr;
    std::shared_ptr<const void> inner_source{};
    std::shared_ptr<const DiscSource> reader{};
    io::Vfs overlays{};
    bool has_overlays = false;
    std::shared_ptr<const std::vector<byte>> executable{};

    mutable std::mutex mutex{};
    mutable ankerl::unordered_dense::set<u32> hydrated_areas{};
    mutable ankerl::unordered_dense::set<u32> catalog_enemy_ids{};
    mutable bool world_map_loaded = false;

    static constexpr bool IsWorldMapRegionArea(u32 area_index) noexcept {
        constexpr std::array<u32, 11u> kWorldMapAreas{16u, 33u, 45u, 65u, 87u, 88u, 104u, 115u, 121u, 151u, 152u};
        for (const u32 id : kWorldMapAreas) {
            if (area_index == id) return true;
        }
        return false;
    }

    void EnsureWorldMapLoaded() const {
        if (owner == nullptr || !reader) return;
        {
            std::scoped_lock lock{mutex};
            if (world_map_loaded) return;
        }
        try {
            const CatalogSource disc(*reader, has_overlays ? &overlays : nullptr);
            bof3::WorldMapContent loaded{};
            bof3::assets::import::LoadWorldMap(disc, loaded);
            std::scoped_lock lock{mutex};
            if (!world_map_loaded) {
                owner->world_map = std::move(loaded);
                world_map_loaded = true;
            }
        } catch (...) {
            // Keep world_map empty if a remote region fetch fails transiently.
        }
    }

    void HydrateAreaEnemies(u32 area_index, const bof3::FieldMap& area) const {
        if (owner == nullptr || !reader) return;
        {
            std::scoped_lock lock{mutex};
            if (!hydrated_areas.insert(area_index).second) return;
        }

        // 1. Populate enemy_catalog immediately from area.units already decoded by LoadArea.
        {
            std::scoped_lock lock{mutex};
            for (const bof3::Enemy& unit : area.units) {
                if (catalog_enemy_ids.insert(unit.id).second) {
                    owner->enemy_catalog.push_back(unit);
                }
            }
        }

        if (area_index >= owner->area_manifest.size() || !executable) return;
        const Str& emi_path = owner->area_manifest[area_index].emi_path;
        if (emi_path.empty()) return;

        // 2. Lazily decode enemy sprites/animations from this area's already-cached EMI archive.
        try {
            const CatalogSource disc(*reader, has_overlays ? &overlays : nullptr);
            const auto archive = ReadArchive(disc, emi_path);
            const auto enc_entry = FindEntry(archive, bof3::assets::formats::kUsaAddresses.encounters);
            if (enc_entry.empty()) return;
            const auto block = bof3::assets::formats::ParseEncounters(enc_entry);
            const auto spawns = ScriptedActors(archive, ByteSpan{*executable}, area_index);
            Opt<AreaSprites> sprites{};

            for (usize local = 0u; local < block.enemies.size(); ++local) {
                const auto& enemy = block.enemies[local];
                if (!enemy.hp) continue;
                const auto actor = enemy.id == kDragonLordEnemyId ? TryResolveDragonLordActor(archive)
                                                                  : ResolveRemoteEnemyActorId(block, local, spawns);
                if (!actor) continue;
                if (!sprites) sprites.emplace(archive);
                const usize ready = enemy.id == kVariantReadyEnemyId ? 1u : 0u;
                bof3::BattleClip idle{};
                sim::RenderImage img{};
                if (enemy.id == kMyriaEnemyId) {
                    if (auto myria = TryBuildMyriaIdle(disc, *sprites); myria && !myria->frames.empty()) {
                        idle = std::move(*myria);
                        img = idle.frames.front();
                    } else {
                        img = sprites->Render(*actor, ready);
                    }
                } else {
                    img = sprites->Render(*actor, ready);
                }

                bof3::BattleAnimation anim{};
                anim.idle = idle.frames.empty() ? sprites->Animation(*actor, ready) : std::move(idle);
                if ((enemy.unknown_15[1] != kEmptySlot || enemy.id == kVariantReadyEnemyId) &&
                    sprites->Available(*actor, 2u)) {
                    anim.attack = sprites->Animation(*actor, 2u);
                }

                std::scoped_lock lock{mutex};
                const usize slot = static_cast<usize>(enemy.id);
                if (slot >= owner->enemies.size()) owner->enemies.resize(slot + 1u);
                if (owner->enemies[slot].rgba.empty() && owner->enemies[slot].view.empty()) {
                    owner->enemies[slot] = std::move(img);
                }
                if (slot >= owner->enemy_animations.size()) owner->enemy_animations.resize(slot + 1u);
                if (owner->enemy_animations[slot].idle.frames.empty()) {
                    owner->enemy_animations[slot] = std::move(anim);
                }
            }
        } catch (...) {
            // Leave already-decoded catalog entries intact if an individual area lacks sprite actors.
        }
    }

    bool Decode(u32 index, bof3::FieldMap& out, Str* error) const {
        if (IsWorldMapRegionArea(index)) EnsureWorldMapLoaded();
        if (inner_fn == nullptr || !inner_fn(inner_ctx, index, &out, error)) return false;
        HydrateAreaEnemies(index, out);
        return true;
    }
};

bool DecodeRemoteAreaWithEnemiesThunk(void* ctx, u32 index, bof3::FieldMap* out, Str* error) {
    if (ctx == nullptr || out == nullptr) return false;
    return static_cast<const RemoteLazyEnemyLoader*>(ctx)->Decode(index, *out, error);
}

void BindRemoteLazyEnemyLoader(bof3::GameContent& content, std::shared_ptr<const DiscSource> reader, io::Vfs overlays,
                               bool has_overlays) {
    if (content.load_area_fn == nullptr || !reader) return;
    auto wrapper = std::make_shared<RemoteLazyEnemyLoader>();
    wrapper->owner = &content;
    wrapper->inner_fn = content.load_area_fn;
    wrapper->inner_ctx = content.area_source_ctx;
    wrapper->inner_source = content.area_source;
    wrapper->reader = std::move(reader);
    wrapper->overlays = std::move(overlays);
    wrapper->has_overlays = has_overlays;
    if (auto exe = wrapper->reader->ReadFileShared("slus_004.22"); exe.has_value()) {
        wrapper->executable = std::move(*exe);
    }

    content.enemies.resize(kRemoteEnemyPreallocSlots);
    content.enemy_animations.resize(kRemoteEnemyPreallocSlots);
    content.enemy_catalog.reserve(kRemoteEnemyCatalogReserve);

    content.area_source_ctx = wrapper.get();
    content.load_area_fn = &DecodeRemoteAreaWithEnemiesThunk;
    content.area_source = std::move(wrapper);

    // Eagerly hydrate just the opening area (1 small EMI) so enemy_catalog is non-empty immediately at startup.
    const u32 opening_area = content.FindAreaIndex("area024").value_or(0u);
    if (opening_area < content.AreaCount()) {
        bof3::FieldMap opening{};
        (void)content.LoadArea(opening_area, opening);
    }
}

} // namespace

extern "C" bool engine_load_content_with_mods(const char* source, Span<const Str> paths, sim::ContentPackage* package,
                                              core::Str* error) {
    if (!source || !package) return false;
    if (error) error->clear();
    try {
        auto reader = std::make_shared<DiscSource>();
        if (const auto ok = reader->Open(source); !ok) throw std::runtime_error(ok.error());
        const auto index = reader->ListFiles();
        const DiscSource& raw_disc = *reader;
        auto mounted = MakeDiscMount(reader);
        if (!mounted) throw std::runtime_error("cannot index the source");
        io::Vfs files;
        files.Add(std::move(*mounted));
        const auto overlays = OverlayFiles(paths);
        const CatalogSource disc(raw_disc, paths.empty() ? nullptr : &overlays);
        auto data = std::make_shared<bof3::GameContent>();
        bof3::assets::import::BindLazyAreaLoader(files, index, overlays, !paths.empty(), *data, reader);
        data->items = bof3::assets::import::LoadItems(disc);
        data->art = bof3::assets::import::LoadArtCatalog(disc);
        data->abilities = bof3::assets::import::LoadAbilities(disc);
        data->stores = bof3::assets::import::LoadStores(disc);
        bof3::assets::import::LowerPartyCatalog(disc, data->Catalog());
        bof3::assets::import::LoadBattleParty(disc, *data);
        bof3::assets::import::LoadScores(disc, *data);
        if (!raw_disc.IsRemote()) {
            bof3::assets::import::LoadEnemyArt(disc, *data, &data->enemy_catalog);
        } else {
            BindRemoteLazyEnemyLoader(*data, reader, overlays, !paths.empty());
        }
        auto media = ResolveMediaCatalogIds(raw_disc, data->scores, data->battle_packages);
        data->score_media_ids = std::move(media.score_media_ids);
        data->battle_media_ids = std::move(media.battle_media_ids);
        data->xa_media_ids = std::move(media.xa_media_ids);
        bof3::assets::import::LoadSystemMessages(disc, *data);
        if (!raw_disc.IsRemote()) {
            bof3::assets::import::LoadWorldMap(disc, data->world_map);
        }
        *package = {bof3::GameContent::kSchema, std::move(data)};
        return true;
    } catch (const std::exception& e) {
        if (error) *error = e.what();
        return false;
    }
}

extern "C" bool engine_load_content(const char* source, sim::ContentPackage* package, Str* error) {
    return engine_load_content_with_mods(source, {}, package, error);
}
} // namespace bof3::assets::import
