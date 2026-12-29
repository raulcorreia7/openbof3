#include <engine/sim/luau_host.hpp>

#include "cooked_codec_internal.hpp"

#include <algorithm>
#include <format>

namespace bof3 {

using namespace ::core;
namespace {

using internal::CookedReader;
using internal::CookedWriter;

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

template <class Ar, class ItemT> void VisitItem(Ar& ar, ItemT& x) {
    ar(x.name, x.id, x.category, x.price, x.pwr, x.def, x.agl, x.slot, x.eligible, x.effect, x.description, x.magnitude,
       x.intl, x.elements, x.flags);
}

template <class Ar, class AbilityT> void VisitAbility(Ar& ar, AbilityT& x) {
    ar(x.name, x.id, x.cost, x.power, x.elements, x.type, x.flags, x.ability_flags, x.description);
}

template <class Ar, class LootT> void VisitLoot(Ar& ar, LootT& x) {
    ar(x.id, x.category, x.rate, x.flags);
}

template <class Ar, class TacticsT> void VisitTactics(Ar& ar, TacticsT& x) {
    ar(x.pattern, x.skills, x.condition, x.modifier, x.mask, x.value);
}

template <class Ar, class EnemyT> void VisitEnemy(Ar& ar, EnemyT& e) {
    ar(e.name, e.id, e.hp, e.pwr, e.def, e.agl, e.xp, e.money, e.level, e.ap, e.intellect);
    VisitLoot(ar, e.drop);
    VisitLoot(ar, e.steal);
    ar(e.skills, e.resistances, e.boss, e.special_id, e.sprite_id, e.action_flags);
    VisitTactics(ar, e.tactics);
    ar.Vec(e.reactions, [](Ar& a, auto& rx) { VisitTactics(a, rx); }, kMinTacticsWireBytes);
}

template <class Ar, class ShopT> void VisitShop(Ar& ar, ShopT& shop) {
    ar.Vec(shop.slots, [](Ar& a, auto& slot) { a(slot.first, slot.second); }, sizeof(u32) * 2u);
}

template <class Ar, class AreaEntryT> void VisitAreaManifestEntry(Ar& ar, AreaEntryT& ae) {
    ar(ae.area_id, ae.emi_path, ae.index);
}

template <class Ar, class WorldMapT> void VisitWorldMap(Ar& ar, WorldMapT& wm) {
    ar.Vec(
        wm.regions,
        [](Ar& a, auto& reg) {
            a.UsizeAsU64(reg.area);
            a.UsizeAsU64(reg.title);
            internal::ArchiveRenderImage(a, reg.marker);
            a.Vec(
                reg.landmarks,
                [](Ar& la, auto& lm) {
                    la.UsizeAsU64(lm.area);
                    internal::ArchiveRenderImage(la, lm.caption);
                    la(lm.guide);
                    la.UsizeAsU64(lm.spot);
                    la(lm.position);
                },
                kMinWorldLandmarkWireBytes);
        },
        kMinWorldRegionWireBytes);
}

template <class MapT, class WriteValFn> void WriteSortedMap(CookedWriter& w, const MapT& m, WriteValFn fn) {
    std::vector<Str> keys;
    keys.reserve(m.size());
    for (const auto& [k, v] : m) keys.push_back(k);
    std::ranges::sort(keys);
    w.Scalar(static_cast<u32>(keys.size()));
    for (const Str& k : keys) {
        w.String(k);
        fn(w, m.at(k));
    }
}

void WritePrototypeDb(CookedWriter& w, const sim::PrototypeDb& db) {
    w.Scalar(db.Frozen());
    const auto cats = db.Categories();
    w.Scalar(static_cast<u32>(cats.size()));
    for (const Str& cat : cats) {
        const auto ids = db.Ids(cat);
        w.String(cat);
        w.Scalar(static_cast<u32>(ids.size()));
        for (const Str& id : ids) {
            const sim::PrototypeRecord* rec = db.find(cat, id);
            w.String(rec->id);
            WriteSortedMap(w, rec->numbers, [](CookedWriter& cw, f64 v) { cw.Scalar(v); });
            WriteSortedMap(w, rec->strings, [](CookedWriter& cw, const Str& v) { cw.String(v); });
            WriteSortedMap(w, rec->flags, [](CookedWriter& cw, bool v) { cw.Scalar(v); });
            w.StrVec(rec->writers);
            w.OptUsize(rec->replacement);
            WriteSortedMap(w, rec->edits, [](CookedWriter& cw, usize v) { cw.UsizeAsU64(v); });
        }
    }
}

template <class ValT, class ReadValFn>
bool ReadNamedMap(CookedReader& r, ankerl::unordered_dense::map<Str, ValT>& out, ReadValFn read_val) {
    u32 n = 0u;
    if (!r.ReadCount<std::pair<Str, ValT>>(n, internal::kMaxReasonableCount, sizeof(u32) + 1u)) return false;
    for (u32 i = 0u; i < n; ++i) {
        Str k;
        ValT v{};
        if (!r.String(k) || !read_val(r, v)) return false;
        out.emplace(std::move(k), std::move(v));
    }
    return true;
}

bool ReadPrototypeRecord(CookedReader& r, const Str& cat, sim::PrototypeRecord& rec) {
    rec.category = cat;
    return r.String(rec.id) && ReadNamedMap(r, rec.numbers, [](CookedReader& cr, f64& v) { return cr.Scalar(v); }) &&
           ReadNamedMap(r, rec.strings, [](CookedReader& cr, Str& v) { return cr.String(v); }) &&
           ReadNamedMap(r, rec.flags, [](CookedReader& cr, bool& v) { return cr.Scalar(v); }) &&
           r(rec.writers, rec.replacement) &&
           ReadNamedMap(r, rec.edits, [](CookedReader& cr, usize& v) { return cr.UsizeAsU64(v); });
}

bool ReadPrototypeDb(CookedReader& r, sim::PrototypeDb& db) {
    bool frozen = false;
    u32 nc = 0u;
    if (!r.Scalar(frozen) || !r.ReadCount<Str>(nc, internal::kMaxReasonableCount, kMinProtoCategoryWireBytes)) {
        return false;
    }
    for (u32 ci = 0u; ci < nc; ++ci) {
        Str cat;
        u32 ni = 0u;
        if (!r.String(cat) ||
            !r.ReadCount<sim::PrototypeRecord>(ni, internal::kMaxReasonableCount, kMinProtoRecordWireBytes)) {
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

} // namespace

namespace internal {

void WriteEnemy(CookedWriter& w, const Enemy& e) {
    VisitEnemy(w, e);
}

bool ReadEnemy(CookedReader& r, Enemy& e) {
    VisitEnemy(r, e);
    return r.Ok();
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
    CookedWriter w(out);
    w(kHeaderMagic, kFormatVersion, hdr.schema, hdr.area_count, hdr.enemy_anim_shard_count);
    return out;
}

Expected<CookedContentHeader, Str> DecodeCookedHeader(ByteSpan bytes) {
    CookedReader r(bytes);
    u64 magic = 0u;
    u32 version = 0u;
    CookedContentHeader hdr{};
    if (!r(magic, version, hdr.schema, hdr.area_count, hdr.enemy_anim_shard_count)) {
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
    CookedWriter w(out);
    w(content.system_messages);
    static const sim::PrototypeDb empty_db{};
    WritePrototypeDb(w, content.CatalogPtr() != nullptr ? *content.CatalogPtr() : empty_db);
    VisitWorldMap(w, content.world_map);
    w.Vec(content.abilities, [](CookedWriter& cw, const Ability& ab) { VisitAbility(cw, ab); });
    w.Vec(content.stores, [](CookedWriter& cw, const Shop& s) { VisitShop(cw, s); });
    w.Vec(content.items, [](CookedWriter& cw, const Item& item) { VisitItem(cw, item); });
    w.Vec(content.enemy_catalog, [](CookedWriter& cw, const Enemy& e) { internal::WriteEnemy(cw, e); });
    w.Vec(content.area_manifest, [](CookedWriter& cw, const AreaEntry& ae) { VisitAreaManifestEntry(cw, ae); });
    w(content.scores, content.score_media_ids, content.battle_packages, content.battle_media_ids, content.xa_media_ids);
    return out;
}

Expected<void, Str> DecodeCookedCatalog(ByteSpan bytes, GameContent& out) {
    CookedReader r(bytes);
    if (!r(out.system_messages) || !ReadPrototypeDb(r, out.Catalog())) {
        return std::unexpected(Str{"corrupt cooked catalog header"});
    }
    VisitWorldMap(r, out.world_map);
    if (!r.Ok()) return std::unexpected(Str{"corrupt cooked catalog header"});
    if (!r.Vec(
            out.abilities, [](CookedReader& cr, Ability& ab) { VisitAbility(cr, ab); }, kMinAbilityWireBytes) ||
        !r.Vec(
            out.stores, [](CookedReader& cr, Shop& s) { VisitShop(cr, s); }, sizeof(u32)) ||
        !r.Vec(
            out.items, [](CookedReader& cr, Item& item) { VisitItem(cr, item); }, kMinItemWireBytes) ||
        !r.Vec(
            out.enemy_catalog, [](CookedReader& cr, Enemy& e) { (void)internal::ReadEnemy(cr, e); },
            kMinEnemyWireBytes) ||
        !r.Vec(
            out.area_manifest, [](CookedReader& cr, AreaEntry& ae) { VisitAreaManifestEntry(cr, ae); },
            kMinAreaManifestWireBytes)) {
        return std::unexpected(Str{"corrupt cooked catalog table"});
    }
    if (!r(out.scores, out.score_media_ids, out.battle_packages, out.battle_media_ids, out.xa_media_ids)) {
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
