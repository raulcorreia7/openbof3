#include "cooked_codec_internal.hpp"

#include <algorithm>
#include <format>

namespace bof3 {

using namespace ::core;
namespace {

constexpr u64 kHeaderMagic = 0x3130544e'4333424fULL; // "OB3CNT01" LE
constexpr u32 kFormatVersion = 1u;

void WriteItem(std::vector<byte>& out, const Item& item) {
    detail::WriteStr(out, item.name);
    AppendLe<u32>(out, item.id);
    AppendLe<u32>(out, item.category);
    detail::WriteI32(out, item.price);
    detail::WriteI32(out, item.pwr);
    detail::WriteI32(out, item.def);
    detail::WriteI32(out, item.agl);
    AppendLe<u32>(out, item.slot);
    AppendLe<u32>(out, item.eligible);
    AppendLe<u32>(out, item.effect);
    detail::WriteStr(out, item.description);
    AppendLe<u32>(out, item.magnitude);
    detail::WriteI32(out, item.intl);
    AppendLe<u32>(out, item.elements);
    AppendLe<u32>(out, item.flags);
}

bool ReadItem(ByteReader& r, Item& item) {
    return detail::ReadStr(r, item.name) && detail::ReadU32(r, item.id) && detail::ReadU32(r, item.category) &&
           detail::ReadI32(r, item.price) && detail::ReadI32(r, item.pwr) && detail::ReadI32(r, item.def) &&
           detail::ReadI32(r, item.agl) && detail::ReadU32(r, item.slot) && detail::ReadU32(r, item.eligible) &&
           detail::ReadU32(r, item.effect) && detail::ReadStr(r, item.description) &&
           detail::ReadU32(r, item.magnitude) && detail::ReadI32(r, item.intl) && detail::ReadU32(r, item.elements) &&
           detail::ReadU32(r, item.flags);
}

void WriteAbility(std::vector<byte>& out, const Ability& ab) {
    detail::WriteStr(out, ab.name);
    AppendLe<u32>(out, ab.id);
    AppendLe<u32>(out, ab.cost);
    AppendLe<u32>(out, ab.power);
    AppendLe<u32>(out, ab.elements);
    AppendLe<u32>(out, ab.type);
    AppendLe<u32>(out, ab.flags);
    AppendLe<u32>(out, ab.ability_flags);
    detail::WriteStr(out, ab.description);
}

bool ReadAbility(ByteReader& r, Ability& ab) {
    return detail::ReadStr(r, ab.name) && detail::ReadU32(r, ab.id) && detail::ReadU32(r, ab.cost) &&
           detail::ReadU32(r, ab.power) && detail::ReadU32(r, ab.elements) && detail::ReadU32(r, ab.type) &&
           detail::ReadU32(r, ab.flags) && detail::ReadU32(r, ab.ability_flags) && detail::ReadStr(r, ab.description);
}

void WriteLoot(std::vector<byte>& out, const Loot& l) {
    AppendLe<u32>(out, l.id);
    AppendLe<u32>(out, l.category);
    AppendLe<u32>(out, l.rate);
    AppendLe<u32>(out, l.flags);
}

bool ReadLoot(ByteReader& r, Loot& l) noexcept {
    return detail::ReadU32(r, l.id) && detail::ReadU32(r, l.category) && detail::ReadU32(r, l.rate) &&
           detail::ReadU32(r, l.flags);
}

void WriteTactics(std::vector<byte>& out, const Tactics& t) {
    AppendLe<u32>(out, t.pattern);
    detail::WriteU32Vec(out, t.skills);
    AppendLe<u32>(out, t.condition);
    AppendLe<u32>(out, t.modifier);
    AppendLe<u32>(out, t.mask);
    AppendLe<u32>(out, t.value);
}

bool ReadTactics(ByteReader& r, Tactics& t) {
    return detail::ReadU32(r, t.pattern) && detail::ReadU32Vec(r, t.skills) && detail::ReadU32(r, t.condition) &&
           detail::ReadU32(r, t.modifier) && detail::ReadU32(r, t.mask) && detail::ReadU32(r, t.value);
}

bool ReadEnemyCore(ByteReader& r, Enemy& e) {
    return detail::ReadStr(r, e.name) && detail::ReadU32(r, e.id) && detail::ReadI32(r, e.hp) &&
           detail::ReadI32(r, e.pwr) && detail::ReadI32(r, e.def) && detail::ReadI32(r, e.agl) &&
           detail::ReadI32(r, e.xp) && detail::ReadI32(r, e.money);
}

bool ReadEnemyMeta(ByteReader& r, Enemy& e) {
    return detail::ReadU32(r, e.level) && detail::ReadU32(r, e.ap) && detail::ReadU32(r, e.intellect) &&
           ReadLoot(r, e.drop) && ReadLoot(r, e.steal) && detail::ReadU32Vec(r, e.skills) &&
           detail::ReadU8Vec(r, e.resistances) && detail::ReadBool(r, e.boss) && detail::ReadU32(r, e.special_id) &&
           detail::ReadU32(r, e.sprite_id) && detail::ReadU32(r, e.action_flags) && ReadTactics(r, e.tactics);
}

template <class MapT, class WriteValFn> void WriteSortedMap(std::vector<byte>& out, const MapT& m, WriteValFn fn) {
    std::vector<Str> keys;
    keys.reserve(m.size());
    for (const auto& [k, v] : m) keys.push_back(k);
    std::ranges::sort(keys);
    AppendLe<u32>(out, static_cast<u32>(keys.size()));
    for (const Str& k : keys) {
        detail::WriteStr(out, k);
        fn(out, m.at(k));
    }
}

void WritePrototypeDb(std::vector<byte>& out, const sim::PrototypeDb& db) {
    detail::WriteBool(out, db.Frozen());
    const auto cats = db.Categories();
    AppendLe<u32>(out, static_cast<u32>(cats.size()));
    for (const Str& cat : cats) {
        const auto ids = db.Ids(cat);
        detail::WriteStr(out, cat);
        AppendLe<u32>(out, static_cast<u32>(ids.size()));
        for (const Str& id : ids) {
            const sim::PrototypeRecord* rec = db.find(cat, id);
            detail::WriteStr(out, rec->id);
            WriteSortedMap(out, rec->numbers, [](std::vector<byte>& b, f64 v) { detail::WriteF64(b, v); });
            WriteSortedMap(out, rec->strings, [](std::vector<byte>& b, const Str& v) { detail::WriteStr(b, v); });
            WriteSortedMap(out, rec->flags, [](std::vector<byte>& b, bool v) { detail::WriteBool(b, v); });
            detail::WriteStrVec(out, rec->writers);
            detail::WriteOptUsize(out, rec->replacement);
            WriteSortedMap(out, rec->edits,
                           [](std::vector<byte>& b, usize v) { AppendLe<u64>(b, static_cast<u64>(v)); });
        }
    }
}

template <class ValT, class ReadValFn>
bool ReadNamedMap(ByteReader& r, ankerl::unordered_dense::map<Str, ValT>& out, ReadValFn read_val) {
    u32 n = 0u;
    if (!detail::ReadCount<u32>(r, n)) return false;
    for (u32 i = 0u; i < n; ++i) {
        Str k;
        ValT v{};
        if (!detail::ReadStr(r, k) || !read_val(r, v)) return false;
        out.emplace(std::move(k), std::move(v));
    }
    return true;
}

bool ReadPrototypeRecord(ByteReader& r, const Str& cat, sim::PrototypeRecord& rec) {
    rec.category = cat;
    if (!detail::ReadStr(r, rec.id)) return false;
    if (!ReadNamedMap(r, rec.numbers, detail::ReadF64) || !ReadNamedMap(r, rec.strings, detail::ReadStr) ||
        !ReadNamedMap(r, rec.flags, detail::ReadBool)) {
        return false;
    }
    if (!detail::ReadStrVec(r, rec.writers) || !detail::ReadOptUsize(r, rec.replacement)) return false;
    return ReadNamedMap(r, rec.edits, [](ByteReader& reader, usize& v) {
        u64 raw = 0u;
        if (!detail::ReadU64(reader, raw)) return false;
        v = static_cast<usize>(raw);
        return true;
    });
}

bool ReadPrototypeDb(ByteReader& r, sim::PrototypeDb& db) {
    bool frozen = false;
    u32 nc = 0u;
    if (!detail::ReadBool(r, frozen) || !detail::ReadCount<u32>(r, nc)) return false;
    for (u32 ci = 0u; ci < nc; ++ci) {
        Str cat;
        u32 ni = 0u;
        if (!detail::ReadStr(r, cat) || !detail::ReadCount<u32>(r, ni)) return false;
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
        detail::WriteRenderImage(out, reg.marker);
        AppendLe<u32>(out, static_cast<u32>(reg.landmarks.size()));
        for (const auto& lm : reg.landmarks) {
            AppendLe<u64>(out, static_cast<u64>(lm.area));
            detail::WriteRenderImage(out, lm.caption);
            detail::WriteU32Vec(out, lm.guide);
            AppendLe<u64>(out, static_cast<u64>(lm.spot));
            detail::WriteVec2(out, lm.position);
        }
    }
}

bool ReadWorldMap(ByteReader& r, WorldMapContent& wm) {
    u32 nr = 0u;
    if (!detail::ReadCount<u32>(r, nr)) return false;
    wm.regions.resize(nr);
    for (auto& reg : wm.regions) {
        u64 area = 0u;
        u64 title = 0u;
        u32 nl = 0u;
        if (!detail::ReadU64(r, area) || !detail::ReadU64(r, title) || !detail::ReadRenderImage(r, reg.marker) ||
            !detail::ReadCount<u32>(r, nl)) {
            return false;
        }
        reg.area = static_cast<usize>(area);
        reg.title = static_cast<usize>(title);
        reg.landmarks.resize(nl);
        for (auto& lm : reg.landmarks) {
            u64 la = 0u;
            u64 spot = 0u;
            if (!detail::ReadU64(r, la) || !detail::ReadRenderImage(r, lm.caption) ||
                !detail::ReadU32Vec(r, lm.guide) || !detail::ReadU64(r, spot) || !detail::ReadVec2(r, lm.position)) {
                return false;
            }
            lm.area = static_cast<usize>(la);
            lm.spot = static_cast<usize>(spot);
        }
    }
    return true;
}

bool ReadShopEntry(ByteReader& r, Shop& shop) {
    return detail::ReadVec(r, shop.slots, [](ByteReader& reader, std::pair<u32, u32>& slot) {
        return detail::ReadU32(reader, slot.first) && detail::ReadU32(reader, slot.second);
    });
}

bool ReadAreaManifestEntry(ByteReader& r, AreaEntry& ae) {
    return detail::ReadStr(r, ae.area_id) && detail::ReadStr(r, ae.emi_path) && detail::ReadU32(r, ae.index);
}

} // namespace

namespace detail {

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

bool ReadEnemy(ByteReader& r, Enemy& e) {
    if (!ReadEnemyCore(r, e) || !ReadEnemyMeta(r, e)) return false;
    u32 nr = 0u;
    if (!ReadCount<u32>(r, nr)) return false;
    e.reactions.resize(nr);
    for (Tactics& rx : e.reactions) {
        if (!ReadTactics(r, rx)) return false;
    }
    return true;
}

} // namespace detail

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
    ByteReader r(bytes);
    u64 magic = 0u;
    u32 version = 0u;
    CookedContentHeader hdr{};
    if (!detail::ReadU64(r, magic) || !detail::ReadU32(r, version) || !detail::ReadU64(r, hdr.schema) ||
        !detail::ReadU32(r, hdr.area_count) || !detail::ReadU32(r, hdr.enemy_anim_shard_count)) {
        return std::unexpected(Str{"truncated cooked header"});
    }
    if (magic != kHeaderMagic || version != kFormatVersion || hdr.schema != GameContent::kSchema) {
        return std::unexpected(Str{"incompatible cooked content header"});
    }
    return hdr;
}

std::vector<byte> EncodeCookedCatalog(const GameContent& content) {
    std::vector<byte> out;
    detail::WriteStrVec(out, content.system_messages);
    WritePrototypeDb(out, content.catalog);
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
    for (const Enemy& e : content.enemy_catalog) detail::WriteEnemy(out, e);
    AppendLe<u32>(out, static_cast<u32>(content.area_manifest.size()));
    for (const AreaEntry& ae : content.area_manifest) {
        detail::WriteStr(out, ae.area_id);
        detail::WriteStr(out, ae.emi_path);
        AppendLe<u32>(out, ae.index);
    }
    detail::WriteStrVec(out, content.scores);
    detail::WriteU32Vec(out, content.score_media_ids);
    detail::WriteStrVec(out, content.battle_packages);
    detail::WriteU32Vec(out, content.battle_media_ids);
    detail::WriteU32Vec(out, content.xa_media_ids);
    return out;
}

Expected<void, Str> DecodeCookedCatalog(ByteSpan bytes, GameContent& out) {
    ByteReader r(bytes);
    if (!detail::ReadStrVec(r, out.system_messages) || !ReadPrototypeDb(r, out.catalog) ||
        !ReadWorldMap(r, out.world_map)) {
        return std::unexpected(Str{"corrupt cooked catalog header"});
    }
    if (!detail::ReadVec(r, out.abilities, ReadAbility) || !detail::ReadVec(r, out.stores, ReadShopEntry) ||
        !detail::ReadVec(r, out.items, ReadItem) || !detail::ReadVec(r, out.enemy_catalog, detail::ReadEnemy) ||
        !detail::ReadVec(r, out.area_manifest, ReadAreaManifestEntry)) {
        return std::unexpected(Str{"corrupt cooked catalog table"});
    }
    if (!detail::ReadStrVec(r, out.scores) || !detail::ReadU32Vec(r, out.score_media_ids) ||
        !detail::ReadStrVec(r, out.battle_packages) || !detail::ReadU32Vec(r, out.battle_media_ids) ||
        !detail::ReadU32Vec(r, out.xa_media_ids)) {
        return std::unexpected(Str{"corrupt cooked media catalog"});
    }
    return {};
}

} // namespace bof3
