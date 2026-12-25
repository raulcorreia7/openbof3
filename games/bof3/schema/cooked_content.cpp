#include <bof3/schema/cooked_content.hpp>
#include <engine/core/bytes.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <format>

namespace bof3 {

namespace {

constexpr u64 kHeaderMagic = 0x3130544e'4333424fULL; // "OB3CNT01" LE
constexpr u32 kFormatVersion = 1u;
constexpr u32 kMaxReasonableCount = 16u * 1024u * 1024u;
constexpr u32 kMaxReasonableBytes = 64u * 1024u * 1024u;

void WriteU8(std::vector<byte>& out, u8 v) {
    out.push_back(static_cast<byte>(v));
}

void WriteBool(std::vector<byte>& out, bool v) {
    WriteU8(out, v ? 1u : 0u);
}

void WriteF32(std::vector<byte>& out, f32 v) {
    AppendLe<u32>(out, std::bit_cast<u32>(v));
}

void WriteF64(std::vector<byte>& out, f64 v) {
    AppendLe<u64>(out, std::bit_cast<u64>(v));
}

void WriteI32(std::vector<byte>& out, i32 v) {
    AppendLe<u32>(out, static_cast<u32>(v));
}

void WriteVec2(std::vector<byte>& out, Vec2 v) {
    WriteF32(out, v.x);
    WriteF32(out, v.y);
}

void WriteVec3(std::vector<byte>& out, Vec3 v) {
    WriteF32(out, v.x);
    WriteF32(out, v.y);
    WriteF32(out, v.z);
}

void WriteVec4(std::vector<byte>& out, Vec4 v) {
    WriteF32(out, v.x);
    WriteF32(out, v.y);
    WriteF32(out, v.z);
    WriteF32(out, v.w);
}

void WriteBytes(std::vector<byte>& out, ByteSpan data) {
    AppendLe<u32>(out, static_cast<u32>(data.size()));
    out.insert(out.end(), data.begin(), data.end());
}

void WriteU8Vec(std::vector<byte>& out, Span<const u8> data) {
    AppendLe<u32>(out, static_cast<u32>(data.size()));
    for (const u8 b : data) out.push_back(static_cast<byte>(b));
}

void WriteStr(std::vector<byte>& out, StrView s) {
    AppendLe<u32>(out, static_cast<u32>(s.size()));
    const auto* raw = reinterpret_cast<const byte*>(s.data());
    out.insert(out.end(), raw, raw + s.size());
}

void WriteU16Vec(std::vector<byte>& out, Span<const u16> vals) {
    AppendLe<u32>(out, static_cast<u32>(vals.size()));
    for (const u16 v : vals) AppendLe<u16>(out, v);
}

void WriteU32Vec(std::vector<byte>& out, Span<const u32> vals) {
    AppendLe<u32>(out, static_cast<u32>(vals.size()));
    for (const u32 v : vals) AppendLe<u32>(out, v);
}

void WriteStrVec(std::vector<byte>& out, Span<const Str> vals) {
    AppendLe<u32>(out, static_cast<u32>(vals.size()));
    for (const Str& s : vals) WriteStr(out, s);
}

template <class T> bool ReadCount(ByteReader& r, u32& out, u32 limit = kMaxReasonableCount) noexcept {
    const auto v = r.Le<u32>();
    if (!v || *v > limit) return false;
    out = *v;
    return true;
}

bool ReadU8(ByteReader& r, u8& out) noexcept {
    const auto v = r.Le<u8>();
    if (!v) return false;
    out = *v;
    return true;
}

bool ReadU16(ByteReader& r, u16& out) noexcept {
    const auto v = r.Le<u16>();
    if (!v) return false;
    out = *v;
    return true;
}

bool ReadU32(ByteReader& r, u32& out) noexcept {
    const auto v = r.Le<u32>();
    if (!v) return false;
    out = *v;
    return true;
}

bool ReadU64(ByteReader& r, u64& out) noexcept {
    const auto v = r.Le<u64>();
    if (!v) return false;
    out = *v;
    return true;
}

bool ReadI32(ByteReader& r, i32& out) noexcept {
    u32 raw = 0u;
    if (!ReadU32(r, raw)) return false;
    out = static_cast<i32>(raw);
    return true;
}

bool ReadBool(ByteReader& r, bool& out) noexcept {
    u8 raw = 0u;
    if (!ReadU8(r, raw) || raw > 1u) return false;
    out = raw != 0u;
    return true;
}

bool ReadF32(ByteReader& r, f32& out) noexcept {
    u32 raw = 0u;
    if (!ReadU32(r, raw)) return false;
    out = std::bit_cast<f32>(raw);
    return true;
}

bool ReadF64(ByteReader& r, f64& out) noexcept {
    u64 raw = 0u;
    if (!ReadU64(r, raw)) return false;
    out = std::bit_cast<f64>(raw);
    return true;
}

bool ReadVec2(ByteReader& r, Vec2& out) noexcept {
    return ReadF32(r, out.x) && ReadF32(r, out.y);
}

bool ReadVec3(ByteReader& r, Vec3& out) noexcept {
    return ReadF32(r, out.x) && ReadF32(r, out.y) && ReadF32(r, out.z);
}

bool ReadVec4(ByteReader& r, Vec4& out) noexcept {
    return ReadF32(r, out.x) && ReadF32(r, out.y) && ReadF32(r, out.z) && ReadF32(r, out.w);
}

bool ReadBytes(ByteReader& r, std::vector<byte>& out) {
    u32 n = 0u;
    if (!ReadCount<u32>(r, n, kMaxReasonableBytes)) return false;
    const auto slice = r.Take(n);
    if (!slice) return false;
    out.assign(slice->begin(), slice->end());
    return true;
}

bool ReadU8Vec(ByteReader& r, std::vector<u8>& out) {
    u32 n = 0u;
    if (!ReadCount<u32>(r, n, kMaxReasonableBytes)) return false;
    const auto slice = r.Take(n);
    if (!slice) return false;
    out.resize(n);
    for (u32 i = 0u; i < n; ++i) out[i] = static_cast<u8>((*slice)[i]);
    return true;
}

bool ReadStr(ByteReader& r, Str& out) {
    u32 n = 0u;
    if (!ReadCount<u32>(r, n, kMaxReasonableBytes)) return false;
    const auto slice = r.Take(n);
    if (!slice) return false;
    out.assign(reinterpret_cast<const char*>(slice->data()), slice->size());
    return true;
}

bool ReadU16Vec(ByteReader& r, std::vector<u16>& out) {
    u32 n = 0u;
    if (!ReadCount<u32>(r, n)) return false;
    out.resize(n);
    for (u16& v : out) {
        if (!ReadU16(r, v)) return false;
    }
    return true;
}

bool ReadU32Vec(ByteReader& r, std::vector<u32>& out) {
    u32 n = 0u;
    if (!ReadCount<u32>(r, n)) return false;
    out.resize(n);
    for (u32& v : out) {
        if (!ReadU32(r, v)) return false;
    }
    return true;
}

bool ReadStrVec(ByteReader& r, std::vector<Str>& out) {
    u32 n = 0u;
    if (!ReadCount<u32>(r, n)) return false;
    out.resize(n);
    for (Str& s : out) {
        if (!ReadStr(r, s)) return false;
    }
    return true;
}

void WriteOptUsize(std::vector<byte>& out, const Opt<usize>& v) {
    WriteBool(out, v.has_value());
    if (v) AppendLe<u64>(out, static_cast<u64>(*v));
}

bool ReadOptUsize(ByteReader& r, Opt<usize>& out) noexcept {
    bool has = false;
    if (!ReadBool(r, has)) return false;
    if (!has) {
        out.reset();
        return true;
    }
    u64 v = 0u;
    if (!ReadU64(r, v)) return false;
    out = static_cast<usize>(v);
    return true;
}

void WriteRenderImage(std::vector<byte>& out, const sim::RenderImage& img) {
    WriteF32(out, img.x);
    WriteF32(out, img.y);
    WriteF32(out, img.w);
    WriteF32(out, img.h);
    AppendLe<u32>(out, img.width);
    AppendLe<u32>(out, img.height);
    AppendLe<u32>(out, img.layer);
    const ByteSpan src = img.view.empty() ? ByteSpan{img.rgba} : img.view;
    WriteBytes(out, src);
}

bool ReadRenderImage(ByteReader& r, sim::RenderImage& img) {
    img.view = {};
    return ReadF32(r, img.x) && ReadF32(r, img.y) && ReadF32(r, img.w) && ReadF32(r, img.h) && ReadU32(r, img.width) &&
           ReadU32(r, img.height) && ReadU32(r, img.layer) && ReadBytes(r, img.rgba);
}

void WriteClip(std::vector<byte>& out, const BattleClip& clip) {
    AppendLe<u32>(out, clip.loop_start);
    AppendLe<u32>(out, static_cast<u32>(clip.frames.size()));
    for (const sim::RenderImage& img : clip.frames) WriteRenderImage(out, img);
    AppendLe<u32>(out, static_cast<u32>(clip.steps.size()));
    for (const BattleStep& step : clip.steps) {
        AppendLe<u32>(out, step.end_tick);
        AppendLe<u32>(out, step.frame);
    }
}

bool ReadClip(ByteReader& r, BattleClip& clip) {
    if (!ReadU32(r, clip.loop_start)) return false;
    u32 nf = 0u;
    if (!ReadCount<u32>(r, nf)) return false;
    clip.frames.resize(nf);
    for (sim::RenderImage& img : clip.frames) {
        if (!ReadRenderImage(r, img)) return false;
    }
    u32 ns = 0u;
    if (!ReadCount<u32>(r, ns)) return false;
    clip.steps.resize(ns);
    for (BattleStep& step : clip.steps) {
        if (!ReadU32(r, step.end_tick) || !ReadU32(r, step.frame)) return false;
    }
    return true;
}

void WriteItem(std::vector<byte>& out, const Item& item) {
    WriteStr(out, item.name);
    AppendLe<u32>(out, item.id);
    AppendLe<u32>(out, item.category);
    WriteI32(out, item.price);
    WriteI32(out, item.pwr);
    WriteI32(out, item.def);
    WriteI32(out, item.agl);
    AppendLe<u32>(out, item.slot);
    AppendLe<u32>(out, item.eligible);
    AppendLe<u32>(out, item.effect);
    WriteStr(out, item.description);
    AppendLe<u32>(out, item.magnitude);
    WriteI32(out, item.intl);
    AppendLe<u32>(out, item.elements);
    AppendLe<u32>(out, item.flags);
}

bool ReadItem(ByteReader& r, Item& item) {
    return ReadStr(r, item.name) && ReadU32(r, item.id) && ReadU32(r, item.category) && ReadI32(r, item.price) &&
           ReadI32(r, item.pwr) && ReadI32(r, item.def) && ReadI32(r, item.agl) && ReadU32(r, item.slot) &&
           ReadU32(r, item.eligible) && ReadU32(r, item.effect) && ReadStr(r, item.description) &&
           ReadU32(r, item.magnitude) && ReadI32(r, item.intl) && ReadU32(r, item.elements) && ReadU32(r, item.flags);
}

void WriteAbility(std::vector<byte>& out, const Ability& ab) {
    WriteStr(out, ab.name);
    AppendLe<u32>(out, ab.id);
    AppendLe<u32>(out, ab.cost);
    AppendLe<u32>(out, ab.power);
    AppendLe<u32>(out, ab.elements);
    AppendLe<u32>(out, ab.type);
    AppendLe<u32>(out, ab.flags);
    AppendLe<u32>(out, ab.ability_flags);
    WriteStr(out, ab.description);
}

bool ReadAbility(ByteReader& r, Ability& ab) {
    return ReadStr(r, ab.name) && ReadU32(r, ab.id) && ReadU32(r, ab.cost) && ReadU32(r, ab.power) &&
           ReadU32(r, ab.elements) && ReadU32(r, ab.type) && ReadU32(r, ab.flags) && ReadU32(r, ab.ability_flags) &&
           ReadStr(r, ab.description);
}

void WriteLoot(std::vector<byte>& out, const Loot& l) {
    AppendLe<u32>(out, l.id);
    AppendLe<u32>(out, l.category);
    AppendLe<u32>(out, l.rate);
    AppendLe<u32>(out, l.flags);
}

bool ReadLoot(ByteReader& r, Loot& l) noexcept {
    return ReadU32(r, l.id) && ReadU32(r, l.category) && ReadU32(r, l.rate) && ReadU32(r, l.flags);
}

void WriteTactics(std::vector<byte>& out, const Tactics& t) {
    AppendLe<u32>(out, t.pattern);
    WriteU32Vec(out, t.skills);
    AppendLe<u32>(out, t.condition);
    AppendLe<u32>(out, t.modifier);
    AppendLe<u32>(out, t.mask);
    AppendLe<u32>(out, t.value);
}

bool ReadTactics(ByteReader& r, Tactics& t) {
    return ReadU32(r, t.pattern) && ReadU32Vec(r, t.skills) && ReadU32(r, t.condition) && ReadU32(r, t.modifier) &&
           ReadU32(r, t.mask) && ReadU32(r, t.value);
}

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

bool ReadEnemyCore(ByteReader& r, Enemy& e) {
    return ReadStr(r, e.name) && ReadU32(r, e.id) && ReadI32(r, e.hp) && ReadI32(r, e.pwr) && ReadI32(r, e.def) &&
           ReadI32(r, e.agl) && ReadI32(r, e.xp) && ReadI32(r, e.money);
}

bool ReadEnemyMeta(ByteReader& r, Enemy& e) {
    return ReadU32(r, e.level) && ReadU32(r, e.ap) && ReadU32(r, e.intellect) && ReadLoot(r, e.drop) &&
           ReadLoot(r, e.steal) && ReadU32Vec(r, e.skills) && ReadU8Vec(r, e.resistances) && ReadBool(r, e.boss) &&
           ReadU32(r, e.special_id) && ReadU32(r, e.sprite_id) && ReadU32(r, e.action_flags) &&
           ReadTactics(r, e.tactics);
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

template <class MapT, class WriteValFn> void WriteSortedMap(std::vector<byte>& out, const MapT& m, WriteValFn fn) {
    std::vector<Str> keys;
    keys.reserve(m.size());
    for (const auto& [k, v] : m) keys.push_back(k);
    std::ranges::sort(keys);
    AppendLe<u32>(out, static_cast<u32>(keys.size()));
    for (const Str& k : keys) {
        WriteStr(out, k);
        fn(out, m.at(k));
    }
}

void WritePrototypeDb(std::vector<byte>& out, const sim::PrototypeDb& db) {
    WriteBool(out, db.Frozen());
    const auto cats = db.Categories();
    AppendLe<u32>(out, static_cast<u32>(cats.size()));
    for (const Str& cat : cats) {
        const auto ids = db.Ids(cat);
        WriteStr(out, cat);
        AppendLe<u32>(out, static_cast<u32>(ids.size()));
        for (const Str& id : ids) {
            const sim::PrototypeRecord* rec = db.find(cat, id);
            WriteStr(out, rec->id);
            WriteSortedMap(out, rec->numbers, [](std::vector<byte>& b, f64 v) { WriteF64(b, v); });
            WriteSortedMap(out, rec->strings, [](std::vector<byte>& b, const Str& v) { WriteStr(b, v); });
            WriteSortedMap(out, rec->flags, [](std::vector<byte>& b, bool v) { WriteBool(b, v); });
            WriteStrVec(out, rec->writers);
            WriteOptUsize(out, rec->replacement);
            WriteSortedMap(out, rec->edits,
                           [](std::vector<byte>& b, usize v) { AppendLe<u64>(b, static_cast<u64>(v)); });
        }
    }
}

template <class ValT, class ReadValFn>
bool ReadNamedMap(ByteReader& r, ankerl::unordered_dense::map<Str, ValT>& out, ReadValFn read_val) {
    u32 n = 0u;
    if (!ReadCount<u32>(r, n)) return false;
    for (u32 i = 0u; i < n; ++i) {
        Str k;
        ValT v{};
        if (!ReadStr(r, k) || !read_val(r, v)) return false;
        out.emplace(std::move(k), std::move(v));
    }
    return true;
}

bool ReadPrototypeRecord(ByteReader& r, const Str& cat, sim::PrototypeRecord& rec) {
    rec.category = cat;
    if (!ReadStr(r, rec.id)) return false;
    if (!ReadNamedMap(r, rec.numbers, ReadF64) || !ReadNamedMap(r, rec.strings, ReadStr) ||
        !ReadNamedMap(r, rec.flags, ReadBool)) {
        return false;
    }
    if (!ReadStrVec(r, rec.writers) || !ReadOptUsize(r, rec.replacement)) return false;
    return ReadNamedMap(r, rec.edits, [](ByteReader& reader, usize& v) {
        u64 raw = 0u;
        if (!ReadU64(reader, raw)) return false;
        v = static_cast<usize>(raw);
        return true;
    });
}

bool ReadPrototypeDb(ByteReader& r, sim::PrototypeDb& db) {
    bool frozen = false;
    u32 nc = 0u;
    if (!ReadBool(r, frozen) || !ReadCount<u32>(r, nc)) return false;
    for (u32 ci = 0u; ci < nc; ++ci) {
        Str cat;
        u32 ni = 0u;
        if (!ReadStr(r, cat) || !ReadCount<u32>(r, ni)) return false;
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
        WriteRenderImage(out, reg.marker);
        AppendLe<u32>(out, static_cast<u32>(reg.landmarks.size()));
        for (const auto& lm : reg.landmarks) {
            AppendLe<u64>(out, static_cast<u64>(lm.area));
            WriteRenderImage(out, lm.caption);
            WriteU32Vec(out, lm.guide);
            AppendLe<u64>(out, static_cast<u64>(lm.spot));
            WriteVec2(out, lm.position);
        }
    }
}

bool ReadWorldMap(ByteReader& r, WorldMapContent& wm) {
    u32 nr = 0u;
    if (!ReadCount<u32>(r, nr)) return false;
    wm.regions.resize(nr);
    for (auto& reg : wm.regions) {
        u64 area = 0u;
        u64 title = 0u;
        u32 nl = 0u;
        if (!ReadU64(r, area) || !ReadU64(r, title) || !ReadRenderImage(r, reg.marker) || !ReadCount<u32>(r, nl)) {
            return false;
        }
        reg.area = static_cast<usize>(area);
        reg.title = static_cast<usize>(title);
        reg.landmarks.resize(nl);
        for (auto& lm : reg.landmarks) {
            u64 la = 0u;
            u64 spot = 0u;
            if (!ReadU64(r, la) || !ReadRenderImage(r, lm.caption) || !ReadU32Vec(r, lm.guide) || !ReadU64(r, spot) ||
                !ReadVec2(r, lm.position)) {
                return false;
            }
            lm.area = static_cast<usize>(la);
            lm.spot = static_cast<usize>(spot);
        }
    }
    return true;
}

void WritePlacement(std::vector<byte>& out, const Placement& p) {
    AppendLe<u64>(out, p.item_proto_id);
    WriteOptUsize(out, p.message_index);
    AppendLe<u32>(out, static_cast<u32>(p.waypoints.size()));
    for (const Vec2& wp : p.waypoints) WriteVec2(out, wp);
    AppendLe<u32>(out, static_cast<u32>(p.guard.clauses.size()));
    for (const FieldClause& cl : p.guard.clauses) {
        WriteU16Vec(out, cl.keys);
        WriteBool(out, cl.negate);
    }
    WriteClip(out, p.motion);
    WriteRenderImage(out, p.image);
    WriteRenderImage(out, p.opened);
    AppendLe<u32>(out, p.id);
    AppendLe<u32>(out, p.sprite);
    AppendLe<u32>(out, p.value);
    WriteF32(out, p.speed);
    WriteF32(out, p.pause_seconds);
    WriteVec2(out, p.position);
    WriteVec2(out, p.destination);
    WriteVec2(out, p.half_extent);
    WriteBool(out, p.model_index.has_value());
    if (p.model_index) AppendLe<u32>(out, *p.model_index);
    AppendLe<u16>(out, p.talk_ref);
    WriteU8Vec(out, p.script_program);
    WriteU8(out, static_cast<u8>(p.kind));
    WriteBool(out, p.facing_left);
    WriteBool(out, p.route_loops);
    WriteBool(out, p.return_to_previous);
    WriteBool(out, p.blocks_walk);
    WriteBool(out, p.paces);
    WriteU8(out, p.direction);
}

bool ReadPlacementRoutes(ByteReader& r, Placement& p) {
    u32 nw = 0u;
    if (!ReadU64(r, p.item_proto_id) || !ReadOptUsize(r, p.message_index) || !ReadCount<u32>(r, nw)) return false;
    p.waypoints.resize(nw);
    for (Vec2& wp : p.waypoints) {
        if (!ReadVec2(r, wp)) return false;
    }
    u32 ng = 0u;
    if (!ReadCount<u32>(r, ng)) return false;
    p.guard.clauses.resize(ng);
    for (FieldClause& cl : p.guard.clauses) {
        if (!ReadU16Vec(r, cl.keys) || !ReadBool(r, cl.negate)) return false;
    }
    return true;
}

bool ReadPlacementBody(ByteReader& r, Placement& p) {
    return ReadClip(r, p.motion) && ReadRenderImage(r, p.image) && ReadRenderImage(r, p.opened) && ReadU32(r, p.id) &&
           ReadU32(r, p.sprite) && ReadU32(r, p.value) && ReadF32(r, p.speed) && ReadF32(r, p.pause_seconds) &&
           ReadVec2(r, p.position) && ReadVec2(r, p.destination) && ReadVec2(r, p.half_extent);
}

bool ReadPlacementFlags(ByteReader& r, Placement& p) {
    bool has_model = false;
    if (!ReadBool(r, has_model)) return false;
    if (has_model) {
        u32 mid = 0u;
        if (!ReadU32(r, mid)) return false;
        p.model_index = mid;
    } else {
        p.model_index.reset();
    }
    u8 kind_raw = 0u;
    if (!(ReadU16(r, p.talk_ref) && ReadU8Vec(r, p.script_program) && ReadU8(r, kind_raw) &&
          ReadBool(r, p.facing_left) && ReadBool(r, p.route_loops) && ReadBool(r, p.return_to_previous) &&
          ReadBool(r, p.blocks_walk) && ReadBool(r, p.paces) && ReadU8(r, p.direction))) {
        return false;
    }
    p.kind = static_cast<PlacementKind>(kind_raw);
    return true;
}

bool ReadPlacement(ByteReader& r, Placement& p) {
    return ReadPlacementRoutes(r, p) && ReadPlacementBody(r, p) && ReadPlacementFlags(r, p);
}

void WriteCornerArray(std::vector<byte>& out, const std::array<f32, kQuadCornerCount>& arr) {
    for (const f32 v : arr) WriteF32(out, v);
}

bool ReadCornerArray(ByteReader& r, std::array<f32, kQuadCornerCount>& arr) noexcept {
    for (f32& v : arr) {
        if (!ReadF32(r, v)) return false;
    }
    return true;
}

void WriteFieldMapGeometry(std::vector<byte>& out, const FieldMap& area) {
    AppendLe<u32>(out, static_cast<u32>(area.music_zones.size()));
    for (const MusicZone& z : area.music_zones) {
        WriteVec2(out, z.start);
        WriteVec2(out, z.end);
        AppendLe<u32>(out, z.room);
        AppendLe<u32>(out, z.music);
        AppendLe<u32>(out, static_cast<u32>(z.variations.size()));
        for (const auto& [flag, id] : z.variations) {
            AppendLe<u16>(out, flag);
            AppendLe<u32>(out, id);
        }
        AppendLe<u32>(out, z.encounter_rate);
    }
    AppendLe<u32>(out, static_cast<u32>(area.geometry.size()));
    for (const MapQuad& q : area.geometry) {
        for (const Vec3& v : q.vertices) WriteVec3(out, v);
        AppendLe<u32>(out, q.texture);
        AppendLe<u16>(out, q.gate);
        WriteBool(out, q.semi_transparent);
        WriteU8(out, q.abr);
    }
    AppendLe<u32>(out, static_cast<u32>(area.cell_patches.size()));
    for (const CellPatch& cp : area.cell_patches) {
        WriteU8(out, cp.x);
        WriteU8(out, cp.y);
        AppendLe<u16>(out, cp.gate);
        AppendLe<u16>(out, cp.grid);
        WriteU8(out, cp.code);
        AppendLe<u16>(out, static_cast<u16>(cp.flags));
        WriteCornerArray(out, cp.corners);
        WriteBool(out, cp.has_corners);
        WriteBool(out, cp.has_false_branch);
        AppendLe<u16>(out, cp.false_grid);
        WriteU8(out, cp.false_code);
        AppendLe<u16>(out, static_cast<u16>(cp.false_flags));
        WriteCornerArray(out, cp.false_corners);
        WriteBool(out, cp.false_has_corners);
    }
    AppendLe<u32>(out, static_cast<u32>(area.animations.size()));
    for (const TileAnimation& a : area.animations) {
        AppendLe<u32>(out, a.slot);
        AppendLe<u32>(out, a.period);
        AppendLe<u32>(out, static_cast<u32>(a.frames.size()));
        for (const auto& [end_step, slot] : a.frames) {
            AppendLe<u32>(out, end_step);
            AppendLe<u32>(out, slot);
        }
        WriteU8(out, static_cast<u8>(a.gate_kind));
        AppendLe<u32>(out, a.gate_bank);
        AppendLe<u16>(out, a.gate_flag);
        WriteBool(out, a.gate_negated);
        WriteF32(out, a.frame_rate_hz);
    }
    WriteU8Vec(out, area.tile_blend);
    AppendLe<u32>(out, static_cast<u32>(area.models.size()));
    for (const AreaModel& m : area.models) {
        AppendLe<u32>(out, static_cast<u32>(m.quads.size()));
        for (const AreaModelQuad& q : m.quads) {
            for (const Vec3& v : q.vertices) WriteVec3(out, v);
            WriteVec3(out, q.normal);
            for (const Vec2& uv : q.uv) WriteVec2(out, uv);
            AppendLe<u32>(out, q.texture);
        }
        WriteBool(out, m.semi_transparent);
        WriteU8(out, m.abr);
        WriteBool(out, m.lit);
        WriteU8(out, m.sort_bias);
    }
    AppendLe<u32>(out, static_cast<u32>(area.model_textures.size()));
    for (const sim::RenderImage& img : area.model_textures) WriteRenderImage(out, img);
}

bool ReadMusicZones(ByteReader& r, std::vector<MusicZone>& zones) {
    u32 n = 0u;
    if (!ReadCount<u32>(r, n)) return false;
    zones.resize(n);
    for (MusicZone& z : zones) {
        u32 nv = 0u;
        if (!ReadVec2(r, z.start) || !ReadVec2(r, z.end) || !ReadU32(r, z.room) || !ReadU32(r, z.music) ||
            !ReadCount<u32>(r, nv)) {
            return false;
        }
        z.variations.resize(nv);
        for (auto& [flag, id] : z.variations) {
            if (!ReadU16(r, flag) || !ReadU32(r, id)) return false;
        }
        if (!ReadU32(r, z.encounter_rate)) return false;
    }
    return true;
}

bool ReadCellPatchEntry(ByteReader& r, CellPatch& cp) noexcept {
    u16 flags_raw = 0u;
    u16 false_flags_raw = 0u;
    if (!ReadU8(r, cp.x) || !ReadU8(r, cp.y) || !ReadU16(r, cp.gate) || !ReadU16(r, cp.grid) || !ReadU8(r, cp.code) ||
        !ReadU16(r, flags_raw) || !ReadCornerArray(r, cp.corners) || !ReadBool(r, cp.has_corners) ||
        !ReadBool(r, cp.has_false_branch) || !ReadU16(r, cp.false_grid) || !ReadU8(r, cp.false_code) ||
        !ReadU16(r, false_flags_raw) || !ReadCornerArray(r, cp.false_corners) || !ReadBool(r, cp.false_has_corners)) {
        return false;
    }
    cp.flags = static_cast<CellFlags>(flags_raw);
    cp.false_flags = static_cast<CellFlags>(false_flags_raw);
    return true;
}

bool ReadTileAnimEntry(ByteReader& r, TileAnimation& a) {
    u32 nf = 0u;
    u8 gk = 0u;
    if (!ReadU32(r, a.slot) || !ReadU32(r, a.period) || !ReadCount<u32>(r, nf)) return false;
    a.frames.resize(nf);
    for (auto& [end_step, slot] : a.frames) {
        if (!ReadU32(r, end_step) || !ReadU32(r, slot)) return false;
    }
    if (!ReadU8(r, gk) || !ReadU32(r, a.gate_bank) || !ReadU16(r, a.gate_flag) || !ReadBool(r, a.gate_negated) ||
        !ReadF32(r, a.frame_rate_hz)) {
        return false;
    }
    a.gate_kind = static_cast<TileAnimGate>(gk);
    return true;
}

bool ReadMapPatchesAndAnims(ByteReader& r, FieldMap& area) {
    u32 np = 0u;
    if (!ReadCount<u32>(r, np)) return false;
    area.cell_patches.resize(np);
    for (CellPatch& cp : area.cell_patches) {
        if (!ReadCellPatchEntry(r, cp)) return false;
    }
    u32 na = 0u;
    if (!ReadCount<u32>(r, na)) return false;
    area.animations.resize(na);
    for (TileAnimation& a : area.animations) {
        if (!ReadTileAnimEntry(r, a)) return false;
    }
    return true;
}

bool ReadAreaModelQuad(ByteReader& r, AreaModelQuad& q) noexcept {
    for (Vec3& v : q.vertices) {
        if (!ReadVec3(r, v)) return false;
    }
    if (!ReadVec3(r, q.normal)) return false;
    for (Vec2& uv : q.uv) {
        if (!ReadVec2(r, uv)) return false;
    }
    return ReadU32(r, q.texture);
}

bool ReadAreaModels(ByteReader& r, FieldMap& area) {
    u32 nm = 0u;
    if (!ReadCount<u32>(r, nm)) return false;
    area.models.resize(nm);
    for (AreaModel& m : area.models) {
        u32 nq = 0u;
        if (!ReadCount<u32>(r, nq)) return false;
        m.quads.resize(nq);
        for (AreaModelQuad& q : m.quads) {
            if (!ReadAreaModelQuad(r, q)) return false;
        }
        if (!ReadBool(r, m.semi_transparent) || !ReadU8(r, m.abr) || !ReadBool(r, m.lit) || !ReadU8(r, m.sort_bias)) {
            return false;
        }
    }
    u32 nt = 0u;
    if (!ReadCount<u32>(r, nt)) return false;
    area.model_textures.resize(nt);
    for (sim::RenderImage& img : area.model_textures) {
        if (!ReadRenderImage(r, img)) return false;
    }
    return true;
}

bool ReadFieldMapGeometry(ByteReader& r, FieldMap& area) {
    if (!ReadMusicZones(r, area.music_zones)) return false;
    u32 ng = 0u;
    if (!ReadCount<u32>(r, ng)) return false;
    area.geometry.resize(ng);
    for (MapQuad& q : area.geometry) {
        for (Vec3& v : q.vertices) {
            if (!ReadVec3(r, v)) return false;
        }
        if (!ReadU32(r, q.texture) || !ReadU16(r, q.gate) || !ReadBool(r, q.semi_transparent) || !ReadU8(r, q.abr)) {
            return false;
        }
    }
    return ReadMapPatchesAndAnims(r, area) && ReadU8Vec(r, area.tile_blend) && ReadAreaModels(r, area);
}

bool IsPopulated(const BattleAnimation& anim) noexcept {
    return !anim.idle.frames.empty() || !anim.attack.frames.empty();
}

} // namespace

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
    if (!ReadU64(r, magic) || !ReadU32(r, version) || !ReadU64(r, hdr.schema) || !ReadU32(r, hdr.area_count) ||
        !ReadU32(r, hdr.enemy_anim_shard_count)) {
        return std::unexpected(Str{"truncated cooked header"});
    }
    if (magic != kHeaderMagic || version != kFormatVersion || hdr.schema != GameContent::kSchema) {
        return std::unexpected(Str{"incompatible cooked content header"});
    }
    return hdr;
}

std::vector<byte> EncodeCookedCatalog(const GameContent& content) {
    std::vector<byte> out;
    WriteStrVec(out, content.system_messages);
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
    for (const Enemy& e : content.enemy_catalog) WriteEnemy(out, e);
    AppendLe<u32>(out, static_cast<u32>(content.area_manifest.size()));
    for (const AreaEntry& ae : content.area_manifest) {
        WriteStr(out, ae.area_id);
        WriteStr(out, ae.emi_path);
        AppendLe<u32>(out, ae.index);
    }
    WriteStrVec(out, content.scores);
    WriteU32Vec(out, content.score_media_ids);
    WriteStrVec(out, content.battle_packages);
    WriteU32Vec(out, content.battle_media_ids);
    WriteU32Vec(out, content.xa_media_ids);
    return out;
}

template <class T, class ReadItemFn> bool ReadVec(ByteReader& r, std::vector<T>& out, ReadItemFn fn) {
    u32 n = 0u;
    if (!ReadCount<u32>(r, n)) return false;
    out.resize(n);
    return std::ranges::all_of(out, [&](T& item) { return fn(r, item); });
}

bool ReadShopEntry(ByteReader& r, Shop& shop) {
    return ReadVec(r, shop.slots, [](ByteReader& reader, std::pair<u32, u32>& slot) {
        return ReadU32(reader, slot.first) && ReadU32(reader, slot.second);
    });
}

bool ReadAreaManifestEntry(ByteReader& r, AreaEntry& ae) {
    return ReadStr(r, ae.area_id) && ReadStr(r, ae.emi_path) && ReadU32(r, ae.index);
}

Expected<void, Str> DecodeCookedCatalog(ByteSpan bytes, GameContent& out) {
    ByteReader r(bytes);
    if (!ReadStrVec(r, out.system_messages) || !ReadPrototypeDb(r, out.catalog) || !ReadWorldMap(r, out.world_map)) {
        return std::unexpected(Str{"corrupt cooked catalog header"});
    }
    if (!ReadVec(r, out.abilities, ReadAbility) || !ReadVec(r, out.stores, ReadShopEntry) ||
        !ReadVec(r, out.items, ReadItem) || !ReadVec(r, out.enemy_catalog, ReadEnemy) ||
        !ReadVec(r, out.area_manifest, ReadAreaManifestEntry)) {
        return std::unexpected(Str{"corrupt cooked catalog table"});
    }
    if (!ReadStrVec(r, out.scores) || !ReadU32Vec(r, out.score_media_ids) || !ReadStrVec(r, out.battle_packages) ||
        !ReadU32Vec(r, out.battle_media_ids) || !ReadU32Vec(r, out.xa_media_ids)) {
        return std::unexpected(Str{"corrupt cooked media catalog"});
    }
    return {};
}

std::vector<byte> EncodeRenderImageTable(Span<const sim::RenderImage> images, bool sparse) {
    std::vector<byte> out;
    WriteBool(out, sparse);
    AppendLe<u32>(out, static_cast<u32>(images.size()));
    if (!sparse) {
        for (const sim::RenderImage& img : images) WriteRenderImage(out, img);
        return out;
    }
    u32 populated = 0u;
    for (const sim::RenderImage& img : images) {
        if (!img.rgba.empty() || !img.view.empty() || img.width != 0u) ++populated;
    }
    AppendLe<u32>(out, populated);
    for (u32 i = 0u; i < static_cast<u32>(images.size()); ++i) {
        const sim::RenderImage& img = images[i];
        if (img.rgba.empty() && img.view.empty() && img.width == 0u) continue;
        AppendLe<u32>(out, i);
        WriteRenderImage(out, img);
    }
    return out;
}

Expected<std::vector<sim::RenderImage>, Str> DecodeRenderImageTable(ByteSpan bytes) {
    ByteReader r(bytes);
    bool sparse = false;
    u32 total = 0u;
    if (!ReadBool(r, sparse) || !ReadCount<u32>(r, total)) return std::unexpected(Str{"corrupt image table header"});
    std::vector<sim::RenderImage> out(total);
    if (!sparse) {
        for (sim::RenderImage& img : out) {
            if (!ReadRenderImage(r, img)) return std::unexpected(Str{"corrupt dense image"});
        }
        return out;
    }
    u32 populated = 0u;
    if (!ReadCount<u32>(r, populated)) return std::unexpected(Str{"corrupt sparse image count"});
    for (u32 i = 0u; i < populated; ++i) {
        u32 slot = 0u;
        if (!ReadU32(r, slot) || slot >= total || !ReadRenderImage(r, out[slot])) {
            return std::unexpected(Str{"corrupt sparse image entry"});
        }
    }
    return out;
}

std::vector<std::vector<byte>> EncodeBattleAnimationShards(Span<const BattleAnimation> anims,
                                                           u32 max_populated_per_shard) {
    const u32 cap = std::max(1u, max_populated_per_shard);
    std::vector<u32> populated;
    for (u32 i = 0u; i < static_cast<u32>(anims.size()); ++i) {
        if (IsPopulated(anims[i])) populated.push_back(i);
    }
    std::vector<std::vector<byte>> shards;
    for (usize offset = 0u; offset < populated.size(); offset += cap) {
        const usize count = std::min<usize>(cap, populated.size() - offset);
        std::vector<byte> buf;
        AppendLe<u32>(buf, static_cast<u32>(anims.size()));
        AppendLe<u32>(buf, static_cast<u32>(count));
        for (usize j = 0u; j < count; ++j) {
            const u32 slot = populated[offset + j];
            AppendLe<u32>(buf, slot);
            WriteClip(buf, anims[slot].idle);
            WriteClip(buf, anims[slot].attack);
        }
        shards.push_back(std::move(buf));
    }
    return shards;
}

Expected<void, Str> DecodeBattleAnimationShard(ByteSpan bytes, std::vector<BattleAnimation>& out) {
    ByteReader r(bytes);
    u32 total = 0u;
    u32 count = 0u;
    if (!ReadCount<u32>(r, total) || !ReadCount<u32>(r, count)) return std::unexpected(Str{"corrupt animation shard"});
    if (out.size() < total) out.resize(total);
    for (u32 i = 0u; i < count; ++i) {
        u32 slot = 0u;
        if (!ReadU32(r, slot) || slot >= total || !ReadClip(r, out[slot].idle) || !ReadClip(r, out[slot].attack)) {
            return std::unexpected(Str{"corrupt animation entry"});
        }
    }
    return {};
}

std::vector<byte> EncodeFieldMap(const FieldMap& area) {
    std::vector<byte> out;
    WriteStr(out, area.area_id);
    WriteStr(out, area.display_name);
    AppendLe<u32>(out, area.width);
    AppendLe<u32>(out, area.height);
    AppendLe<u32>(out, area.decoded_cell_count);
    WriteU8Vec(out, area.tiles);
    WriteU8Vec(out, area.cell_codes);
    AppendLe<u32>(out, static_cast<u32>(area.setup_lists.size()));
    for (const auto& prog : area.setup_lists) WriteU8Vec(out, prog);
    AppendLe<u32>(out, static_cast<u32>(area.corner_heights.size()));
    for (const auto& ch : area.corner_heights) WriteCornerArray(out, ch);
    AppendLe<u32>(out, static_cast<u32>(area.lifted_corner_heights.size()));
    for (const auto& ch : area.lifted_corner_heights) WriteCornerArray(out, ch);
    AppendLe<u32>(out, static_cast<u32>(area.cell_flags.size()));
    for (const CellFlags cf : area.cell_flags) AppendLe<u16>(out, static_cast<u16>(cf));
    WriteU16Vec(out, area.grid);
    WriteU32Vec(out, area.colors);
    AppendLe<u32>(out, static_cast<u32>(area.placements.size()));
    for (const Placement& p : area.placements) WritePlacement(out, p);
    WriteStrVec(out, area.messages);
    AppendLe<u32>(out, static_cast<u32>(area.message_choices.size()));
    for (const auto& ch : area.message_choices) WriteStrVec(out, ch);
    AppendLe<u32>(out, static_cast<u32>(area.units.size()));
    for (const Enemy& e : area.units) WriteEnemy(out, e);
    AppendLe<u32>(out, static_cast<u32>(area.formations.size()));
    for (const auto& f : area.formations) WriteU32Vec(out, f);
    AppendLe<u32>(out, static_cast<u32>(area.scripted_formations.size()));
    for (const auto& f : area.scripted_formations) WriteU32Vec(out, f);
    WriteU32Vec(out, area.formation_weights);
    WriteU32Vec(out, area.scripted_slots);
    WriteBytes(out, area.atlas);
    AppendLe<u32>(out, area.atlas_width);
    AppendLe<u32>(out, area.atlas_height);
    WriteVec4(out, area.clear_color);
    AppendLe<u32>(out, area.initial_chapter);
    AppendLe<u32>(out, area.last_room);
    WriteFieldMapGeometry(out, area);
    return out;
}

bool ReadFieldMapHeaderAndCells(ByteReader& r, FieldMap& area) {
    if (!(ReadStr(r, area.area_id) && ReadStr(r, area.display_name) && ReadU32(r, area.width) &&
          ReadU32(r, area.height) && ReadU32(r, area.decoded_cell_count) && ReadU8Vec(r, area.tiles) &&
          ReadU8Vec(r, area.cell_codes))) {
        return false;
    }
    const auto read_cf = [](ByteReader& reader, CellFlags& cf) noexcept {
        u16 raw = 0u;
        if (!ReadU16(reader, raw)) return false;
        cf = static_cast<CellFlags>(raw);
        return true;
    };
    return ReadVec(r, area.setup_lists, ReadU8Vec) && ReadVec(r, area.corner_heights, ReadCornerArray) &&
           ReadVec(r, area.lifted_corner_heights, ReadCornerArray) && ReadVec(r, area.cell_flags, read_cf) &&
           ReadU16Vec(r, area.grid) && ReadU32Vec(r, area.colors);
}

bool ReadFieldMapEntitiesAndEncounters(ByteReader& r, FieldMap& area) {
    return ReadVec(r, area.placements, ReadPlacement) && ReadStrVec(r, area.messages) &&
           ReadVec(r, area.message_choices, ReadStrVec) && ReadVec(r, area.units, ReadEnemy) &&
           ReadVec(r, area.formations, ReadU32Vec) && ReadVec(r, area.scripted_formations, ReadU32Vec);
}

bool ReadFieldMapTail(ByteReader& r, FieldMap& area) {
    return ReadU32Vec(r, area.formation_weights) && ReadU32Vec(r, area.scripted_slots) && ReadBytes(r, area.atlas) &&
           ReadU32(r, area.atlas_width) && ReadU32(r, area.atlas_height) && ReadVec4(r, area.clear_color) &&
           ReadU32(r, area.initial_chapter) && ReadU32(r, area.last_room) && ReadFieldMapGeometry(r, area);
}

Expected<FieldMap, Str> DecodeFieldMap(ByteSpan bytes) {
    ByteReader r(bytes);
    FieldMap area{};
    if (!ReadFieldMapHeaderAndCells(r, area)) return std::unexpected(Str{"corrupt field map header"});
    if (!ReadFieldMapEntitiesAndEncounters(r, area))
        return std::unexpected(Str{"corrupt field entities or encounters"});
    if (!ReadFieldMapTail(r, area)) return std::unexpected(Str{"corrupt field atlas or geometry"});
    return area;
}

} // namespace bof3
