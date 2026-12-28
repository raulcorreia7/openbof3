#include <engine/sim/luau_host.hpp>

#include "cooked_codec_internal.hpp"

#include <algorithm>
#include <format>

namespace bof3 {

using namespace ::core;
namespace {

using internal::CookedReader;

constexpr u64 kHeaderMagic = 0x3130544e'4333424fULL; // "OB3CNT01" LE
constexpr u32 kFormatVersion = 1u;
constexpr usize kMinProtoCategoryWireBytes = 8u;
constexpr usize kMinProtoRecordWireBytes = 24u;
constexpr usize kMinWorldRegionWireBytes = 48u;
constexpr usize kMinWorldLandmarkWireBytes = 48u;
constexpr usize kMinTacticsWireBytes = 24u;
constexpr usize kMinAbilityWireBytes = 32u;
constexpr usize kMinItemWireBytes = 48u;
constexpr usize kMinEnemyWireBytes = 64u;
constexpr usize kMinAreaManifestWireBytes = 12u;

void WriteItem(std::vector<byte>& out, const Item& item) {
    internal::WriteStr(out, item.name);
    AppendLe<u32>(out, item.id);
    AppendLe<u32>(out, item.category);
    internal::WriteI32(out, item.price);
    internal::WriteI32(out, item.pwr);
    internal::WriteI32(out, item.def);
    internal::WriteI32(out, item.agl);
    AppendLe<u32>(out, item.slot);
    AppendLe<u32>(out, item.eligible);
    AppendLe<u32>(out, item.effect);
    internal::WriteStr(out, item.description);
    AppendLe<u32>(out, item.magnitude);
    internal::WriteI32(out, item.intl);
    AppendLe<u32>(out, item.elements);
    AppendLe<u32>(out, item.flags);
}

bool ReadItem(CookedReader& r, Item& item) {
    return internal::ReadStr(r, item.name) && internal::ReadU32(r, item.id) && internal::ReadU32(r, item.category) &&
           internal::ReadI32(r, item.price) && internal::ReadI32(r, item.pwr) && internal::ReadI32(r, item.def) &&
           internal::ReadI32(r, item.agl) && internal::ReadU32(r, item.slot) && internal::ReadU32(r, item.eligible) &&
           internal::ReadU32(r, item.effect) && internal::ReadStr(r, item.description) &&
           internal::ReadU32(r, item.magnitude) && internal::ReadI32(r, item.intl) &&
           internal::ReadU32(r, item.elements) && internal::ReadU32(r, item.flags);
}

void WriteAbility(std::vector<byte>& out, const Ability& ab) {
    internal::WriteStr(out, ab.name);
    AppendLe<u32>(out, ab.id);
    AppendLe<u32>(out, ab.cost);
    AppendLe<u32>(out, ab.power);
    AppendLe<u32>(out, ab.elements);
    AppendLe<u32>(out, ab.type);
    AppendLe<u32>(out, ab.flags);
    AppendLe<u32>(out, ab.ability_flags);
    internal::WriteStr(out, ab.description);
}

bool ReadAbility(CookedReader& r, Ability& ab) {
    return internal::ReadStr(r, ab.name) && internal::ReadU32(r, ab.id) && internal::ReadU32(r, ab.cost) &&
           internal::ReadU32(r, ab.power) && internal::ReadU32(r, ab.elements) && internal::ReadU32(r, ab.type) &&
           internal::ReadU32(r, ab.flags) && internal::ReadU32(r, ab.ability_flags) &&
           internal::ReadStr(r, ab.description);
}

void WriteLoot(std::vector<byte>& out, const Loot& l) {
    AppendLe<u32>(out, l.id);
    AppendLe<u32>(out, l.category);
    AppendLe<u32>(out, l.rate);
    AppendLe<u32>(out, l.flags);
}

bool ReadLoot(CookedReader& r, Loot& l) noexcept {
    return internal::ReadU32(r, l.id) && internal::ReadU32(r, l.category) && internal::ReadU32(r, l.rate) &&
           internal::ReadU32(r, l.flags);
}

void WriteTactics(std::vector<byte>& out, const Tactics& t) {
    AppendLe<u32>(out, t.pattern);
    internal::WriteU32Vec(out, t.skills);
    AppendLe<u32>(out, t.condition);
    AppendLe<u32>(out, t.modifier);
    AppendLe<u32>(out, t.mask);
    AppendLe<u32>(out, t.value);
}

bool ReadTactics(CookedReader& r, Tactics& t) {
    return internal::ReadU32(r, t.pattern) && internal::ReadU32Vec(r, t.skills) && internal::ReadU32(r, t.condition) &&
           internal::ReadU32(r, t.modifier) && internal::ReadU32(r, t.mask) && internal::ReadU32(r, t.value);
}

bool ReadEnemyCore(CookedReader& r, Enemy& e) {
    return internal::ReadStr(r, e.name) && internal::ReadU32(r, e.id) && internal::ReadI32(r, e.hp) &&
           internal::ReadI32(r, e.pwr) && internal::ReadI32(r, e.def) && internal::ReadI32(r, e.agl) &&
           internal::ReadI32(r, e.xp) && internal::ReadI32(r, e.money);
}

bool ReadEnemyMeta(CookedReader& r, Enemy& e) {
    return internal::ReadU32(r, e.level) && internal::ReadU32(r, e.ap) && internal::ReadU32(r, e.intellect) &&
           ReadLoot(r, e.drop) && ReadLoot(r, e.steal) && internal::ReadU32Vec(r, e.skills) &&
           internal::ReadU8Vec(r, e.resistances) && internal::ReadBool(r, e.boss) &&
           internal::ReadU32(r, e.special_id) && internal::ReadU32(r, e.sprite_id) &&
           internal::ReadU32(r, e.action_flags) && ReadTactics(r, e.tactics);
}

template <class MapT, class WriteValFn> void WriteSortedMap(std::vector<byte>& out, const MapT& m, WriteValFn fn) {
    std::vector<Str> keys;
    keys.reserve(m.size());
    for (const auto& [k, v] : m) keys.push_back(k);
    std::ranges::sort(keys);
    AppendLe<u32>(out, static_cast<u32>(keys.size()));
    for (const Str& k : keys) {
        internal::WriteStr(out, k);
        fn(out, m.at(k));
    }
}

void WritePrototypeDb(std::vector<byte>& out, const sim::PrototypeDb& db) {
    internal::WriteBool(out, db.Frozen());
    const auto cats = db.Categories();
    AppendLe<u32>(out, static_cast<u32>(cats.size()));
    for (const Str& cat : cats) {
        const auto ids = db.Ids(cat);
        internal::WriteStr(out, cat);
        AppendLe<u32>(out, static_cast<u32>(ids.size()));
        for (const Str& id : ids) {
            const sim::PrototypeRecord* rec = db.find(cat, id);
            internal::WriteStr(out, rec->id);
            WriteSortedMap(out, rec->numbers, [](std::vector<byte>& b, f64 v) { internal::WriteF64(b, v); });
            WriteSortedMap(out, rec->strings, [](std::vector<byte>& b, const Str& v) { internal::WriteStr(b, v); });
            WriteSortedMap(out, rec->flags, [](std::vector<byte>& b, bool v) { internal::WriteBool(b, v); });
            internal::WriteStrVec(out, rec->writers);
            internal::WriteOptUsize(out, rec->replacement);
            WriteSortedMap(out, rec->edits,
                           [](std::vector<byte>& b, usize v) { AppendLe<u64>(b, static_cast<u64>(v)); });
        }
    }
}

template <class ValT, class ReadValFn>
bool ReadNamedMap(CookedReader& r, ankerl::unordered_dense::map<Str, ValT>& out, ReadValFn read_val) {
    u32 n = 0u;
    if (!internal::ReadCount<std::pair<Str, ValT>>(r, n, internal::kMaxReasonableCount, sizeof(u32) + 1u)) return false;
    for (u32 i = 0u; i < n; ++i) {
        Str k;
        ValT v{};
        if (!internal::ReadStr(r, k) || !read_val(r, v)) return false;
        out.emplace(std::move(k), std::move(v));
    }
    return true;
}

bool ReadPrototypeRecord(CookedReader& r, const Str& cat, sim::PrototypeRecord& rec) {
    rec.category = cat;
    if (!internal::ReadStr(r, rec.id)) return false;
    if (!ReadNamedMap(r, rec.numbers, internal::ReadF64) || !ReadNamedMap(r, rec.strings, internal::ReadStr) ||
        !ReadNamedMap(r, rec.flags, internal::ReadBool)) {
        return false;
    }
    if (!internal::ReadStrVec(r, rec.writers) || !internal::ReadOptUsize(r, rec.replacement)) return false;
    return ReadNamedMap(r, rec.edits, [](CookedReader& reader, usize& v) {
        u64 raw = 0u;
        if (!internal::ReadU64(reader, raw)) return false;
        v = static_cast<usize>(raw);
        return true;
    });
}

bool ReadPrototypeDb(CookedReader& r, sim::PrototypeDb& db) {
    bool frozen = false;
    u32 nc = 0u;
    if (!internal::ReadBool(r, frozen) ||
        !internal::ReadCount<Str>(r, nc, internal::kMaxReasonableCount, kMinProtoCategoryWireBytes)) {
        return false;
    }
    for (u32 ci = 0u; ci < nc; ++ci) {
        Str cat;
        u32 ni = 0u;
        if (!internal::ReadStr(r, cat) || !internal::ReadCount<sim::PrototypeRecord>(
                                              r, ni, internal::kMaxReasonableCount, kMinProtoRecordWireBytes)) {
            return false;
        }
        for (u32 ii = 0u; ii < ni; ++ii) {
            sim::PrototypeRecord rec{};
            if (!ReadPrototypeRecord(r, cat, rec)) return false;
            db.Upsert(std::move(rec), {});
        }
    }
    if (frozen) db.Freeze();
    return true;
}

void WriteWorldMap(std::vector<byte>& out, const WorldMapContent& wm) {
    AppendLe<u32>(out, static_cast<u32>(wm.regions.size()));
    for (const auto& reg : wm.regions) {
        AppendLe<u64>(out, static_cast<u64>(reg.area));
        AppendLe<u64>(out, static_cast<u64>(reg.title));
        internal::WriteRenderImage(out, reg.marker);
        AppendLe<u32>(out, static_cast<u32>(reg.landmarks.size()));
        for (const auto& lm : reg.landmarks) {
            AppendLe<u64>(out, static_cast<u64>(lm.area));
            internal::WriteRenderImage(out, lm.caption);
            internal::WriteU32Vec(out, lm.guide);
            AppendLe<u64>(out, static_cast<u64>(lm.spot));
            internal::WriteVec2(out, lm.position);
        }
    }
}

bool ReadWorldMap(CookedReader& r, WorldMapContent& wm) {
    using RegionT = decltype(wm.regions)::value_type;
    u32 nr = 0u;
    if (!internal::ReadCount<RegionT>(r, nr, internal::kMaxReasonableCount, kMinWorldRegionWireBytes)) return false;
    wm.regions.resize(nr);
    for (auto& reg : wm.regions) {
        using LandmarkT = decltype(reg.landmarks)::value_type;
        u64 area = 0u;
        u64 title = 0u;
        u32 nl = 0u;
        if (!internal::ReadU64(r, area) || !internal::ReadU64(r, title) || !internal::ReadRenderImage(r, reg.marker) ||
            !internal::ReadCount<LandmarkT>(r, nl, internal::kMaxReasonableCount, kMinWorldLandmarkWireBytes)) {
            return false;
        }
        reg.area = static_cast<usize>(area);
        reg.title = static_cast<usize>(title);
        reg.landmarks.resize(nl);
        for (auto& lm : reg.landmarks) {
            u64 la = 0u;
            u64 spot = 0u;
            if (!internal::ReadU64(r, la) || !internal::ReadRenderImage(r, lm.caption) ||
                !internal::ReadU32Vec(r, lm.guide) || !internal::ReadU64(r, spot) ||
                !internal::ReadVec2(r, lm.position)) {
                return false;
            }
            lm.area = static_cast<usize>(la);
            lm.spot = static_cast<usize>(spot);
        }
    }
    return true;
}

bool ReadShopEntry(CookedReader& r, Shop& shop) {
    return internal::ReadVec(
        r, shop.slots,
        [](CookedReader& reader, std::pair<u32, u32>& slot) {
            return internal::ReadU32(reader, slot.first) && internal::ReadU32(reader, slot.second);
        },
        sizeof(u32) * 2u);
}

bool ReadAreaManifestEntry(CookedReader& r, AreaEntry& ae) {
    return internal::ReadStr(r, ae.area_id) && internal::ReadStr(r, ae.emi_path) && internal::ReadU32(r, ae.index);
}

} // namespace

namespace internal {

void WriteEnemy(std::vector<byte>& out, const Enemy& e) {
    WriteStr(out, e.name);
    AppendLe<u32>(out, e.id);
    WriteI32(out, e.hp);
    WriteI32(out, e.pwr);
    WriteI32(out, e.def);
    WriteI32(out, e.agl);
    WriteI32(out, e.xp);
    WriteI32(out, e.money);
    AppendLe<u32>(out, e.level);
    AppendLe<u32>(out, e.ap);
    AppendLe<u32>(out, e.intellect);
    WriteLoot(out, e.drop);
    WriteLoot(out, e.steal);
    WriteU32Vec(out, e.skills);
    WriteU8Vec(out, e.resistances);
    WriteBool(out, e.boss);
    AppendLe<u32>(out, e.special_id);
    AppendLe<u32>(out, e.sprite_id);
    AppendLe<u32>(out, e.action_flags);
    WriteTactics(out, e.tactics);
    AppendLe<u32>(out, static_cast<u32>(e.reactions.size()));
    for (const Tactics& rx : e.reactions) WriteTactics(out, rx);
}

bool ReadEnemy(CookedReader& r, Enemy& e) {
    if (!ReadEnemyCore(r, e) || !ReadEnemyMeta(r, e)) return false;
    u32 nr = 0u;
    if (!ReadCount<Tactics>(r, nr, kMaxReasonableCount, kMinTacticsWireBytes)) return false;
    e.reactions.resize(nr);
    for (Tactics& rx : e.reactions) {
        if (!ReadTactics(r, rx)) return false;
    }
    return true;
}

} // namespace internal

Str CookedEnemyAnimShardPath(u32 shard_index) {
    return std::format("cooked/bof3/enemy_anim/shard_{:02}.bin", shard_index);
}

Str CookedAreaPath(u32 area_index) {
    return std::format("cooked/bof3/areas/area_{:04}.bin", area_index);
}

std::vector<byte> EncodeCookedHeader(const CookedContentHeader& hdr) {
    std::vector<byte> out;
    AppendLe<u64>(out, kHeaderMagic);
    AppendLe<u32>(out, kFormatVersion);
    AppendLe<u64>(out, hdr.schema);
    AppendLe<u32>(out, hdr.area_count);
    AppendLe<u32>(out, hdr.enemy_anim_shard_count);
    return out;
}

Expected<CookedContentHeader, Str> DecodeCookedHeader(ByteSpan bytes) {
    CookedReader r(bytes);
    u64 magic = 0u;
    u32 version = 0u;
    CookedContentHeader hdr{};
    if (!internal::ReadU64(r, magic) || !internal::ReadU32(r, version) || !internal::ReadU64(r, hdr.schema) ||
        !internal::ReadU32(r, hdr.area_count) || !internal::ReadU32(r, hdr.enemy_anim_shard_count)) {
        return std::unexpected(Str{"truncated cooked header"});
    }
    if (magic != kHeaderMagic || version != kFormatVersion || hdr.schema != GameContent::kSchema) {
        return std::unexpected(Str{"incompatible cooked content header"});
    }
    return hdr;
}

sim::PrototypeDb& GameContent::Catalog() {
    if (!catalog_ptr) catalog_ptr = std::make_shared<sim::PrototypeDb>();
    return *catalog_ptr;
}

std::vector<byte> EncodeCookedCatalog(const GameContent& content) {
    std::vector<byte> out;
    internal::WriteStrVec(out, content.system_messages);
    static const sim::PrototypeDb empty_db{};
    WritePrototypeDb(out, content.CatalogPtr() != nullptr ? *content.CatalogPtr() : empty_db);
    WriteWorldMap(out, content.world_map);
    AppendLe<u32>(out, static_cast<u32>(content.abilities.size()));
    for (const Ability& ab : content.abilities) WriteAbility(out, ab);
    AppendLe<u32>(out, static_cast<u32>(content.stores.size()));
    for (const Shop& shop : content.stores) {
        AppendLe<u32>(out, static_cast<u32>(shop.slots.size()));
        for (const auto& [cat, id] : shop.slots) {
            AppendLe<u32>(out, cat);
            AppendLe<u32>(out, id);
        }
    }
    AppendLe<u32>(out, static_cast<u32>(content.items.size()));
    for (const Item& item : content.items) WriteItem(out, item);
    AppendLe<u32>(out, static_cast<u32>(content.enemy_catalog.size()));
    for (const Enemy& e : content.enemy_catalog) internal::WriteEnemy(out, e);
    AppendLe<u32>(out, static_cast<u32>(content.area_manifest.size()));
    for (const AreaEntry& ae : content.area_manifest) {
        internal::WriteStr(out, ae.area_id);
        internal::WriteStr(out, ae.emi_path);
        AppendLe<u32>(out, ae.index);
    }
    internal::WriteStrVec(out, content.scores);
    internal::WriteU32Vec(out, content.score_media_ids);
    internal::WriteStrVec(out, content.battle_packages);
    internal::WriteU32Vec(out, content.battle_media_ids);
    internal::WriteU32Vec(out, content.xa_media_ids);
    return out;
}

Expected<void, Str> DecodeCookedCatalog(ByteSpan bytes, GameContent& out) {
    CookedReader r(bytes);
    if (!internal::ReadStrVec(r, out.system_messages) || !ReadPrototypeDb(r, out.Catalog()) ||
        !ReadWorldMap(r, out.world_map)) {
        return std::unexpected(Str{"corrupt cooked catalog header"});
    }
    if (!internal::ReadVec(r, out.abilities, ReadAbility, kMinAbilityWireBytes) ||
        !internal::ReadVec(r, out.stores, ReadShopEntry, sizeof(u32)) ||
        !internal::ReadVec(r, out.items, ReadItem, kMinItemWireBytes) ||
        !internal::ReadVec(r, out.enemy_catalog, internal::ReadEnemy, kMinEnemyWireBytes) ||
        !internal::ReadVec(r, out.area_manifest, ReadAreaManifestEntry, kMinAreaManifestWireBytes)) {
        return std::unexpected(Str{"corrupt cooked catalog table"});
    }
    if (!internal::ReadStrVec(r, out.scores) || !internal::ReadU32Vec(r, out.score_media_ids) ||
        !internal::ReadStrVec(r, out.battle_packages) || !internal::ReadU32Vec(r, out.battle_media_ids) ||
        !internal::ReadU32Vec(r, out.xa_media_ids)) {
        return std::unexpected(Str{"corrupt cooked media catalog"});
    }
    return {};
}

Str ScoreName(const Str& package, u32 slot) {
    return "Music  " + package + " / " + std::to_string(slot);
}

u32 MusicZone::Track(const FieldStory& story, u32 chapter) const {
    for (const auto& [flag, id] : variations) {
        if (story.Test(flag, chapter, room)) return id;
    }
    return music;
}

const MusicZone* FieldMap::Zone(Vec2 position) const {
    for (const auto& region : music_zones) {
        if (position.x >= region.start.x && position.y >= region.start.y && position.x < region.end.x &&
            position.y < region.end.y) {
            return &region;
        }
    }
    return nullptr;
}

bool Placement::Active(const FieldStory& story, const FieldMap& data) const {
    if (story.room) return guard.Matches(story, data.initial_chapter, *story.room);
    for (u32 room = 0; room <= data.last_room; ++room) {
        if (guard.Matches(story, data.initial_chapter, room)) return true;
    }
    return false;
}

bool GameContent::LoadArea(u32 index, FieldMap& out, Str* error) const {
    if (index < areas.size() && !areas[index].area_id.empty()) {
        out = areas[index];
        return true;
    }
    if (load_area_fn != nullptr && area_source_ctx != nullptr) {
        return load_area_fn(area_source_ctx, index, &out, error);
    }
    if (error != nullptr) *error = "area loader unavailable";
    return false;
}

Opt<u32> GameContent::FindAreaIndex(StrView area_id) const noexcept {
    for (const auto& entry : area_manifest) {
        if (entry.area_id == area_id) return entry.index;
    }
    for (usize i = 0; i < areas.size(); ++i) {
        if (areas[i].area_id == area_id) return static_cast<u32>(i);
    }
    return {};
}

const GameContent& GetGameContent(const sim::HostBridge& host) {
    if (host.content.schema == GameContent::kSchema && host.content.data) {
        return *static_cast<const GameContent*>(host.content.data.get());
    }
    static const GameContent empty{};
    return empty;
}

} // namespace bof3
