#include "diary.hpp"

#include <bof3/enhanced_services.hpp>
#include <foundation/base/bytes.hpp>
#include <foundation/base/hash.hpp>

#include "session.hpp"

#include <algorithm>
#include <bit>
#include <cmath>

namespace bof3 {
namespace {

using foundation::base::append_le;
using foundation::base::fnv1a64;

// The on-disk envelope checks the complete payload against accidental corruption.
// It never loads an EnTT memory image or externally supplied entity identifiers.
constexpr u32 kDiaryMagic = 0x52414944u; // DIAR
constexpr u32 kDiaryVersion = 1u;

class Writer {
public:
    std::vector<byte> bytes;

    bool operator()(const auto&... values) { return (put(values) && ...); }

    bool list(const auto& values, auto element) {
        if (!size(values.size())) return false;
        return std::ranges::all_of(values, element);
    }

private:
    bool size(usize count) {
        if (!std::in_range<u32>(count)) return false;
        return put(static_cast<u32>(count));
    }

    bool put(std::unsigned_integral auto value) {
        append_le(bytes, value);
        return true;
    }

    bool put(i64 value) { return put(std::bit_cast<u64>(value)); }
    bool put(f32 value) { return std::isfinite(value) && put(std::bit_cast<u32>(value)); }
    bool put(FormationKind value) { return put(static_cast<u8>(value)); }
    bool put(bool value) { return put(static_cast<u8>(value)); }

    bool put(StrView value) {
        if (!size(value.size())) return false;
        bytes.append_range(std::as_bytes(std::span{value}));
        return true;
    }
};

class Reader {
public:
    explicit Reader(ByteSpan bytes) : input_(bytes) {}
    [[nodiscard]] usize remaining() const noexcept { return input_.remaining(); }

    bool operator()(auto&... values) { return (get(values) && ...); }

    bool list(auto& values, auto element) {
        u32 count = 0;
        // Every element occupies at least one length or scalar. Grow only as data is consumed.
        if (!get(count) || count > remaining() / sizeof(u32)) return false;
        for (u32 i = 0; i < count; ++i) {
            if (!element(values.emplace_back())) return false;
        }
        return true;
    }

private:
    foundation::base::byte_reader input_;

    template <std::unsigned_integral T> bool get(T& value) {
        const auto result = input_.le<T>();
        if (!result) return false;
        value = *result;
        return true;
    }

    bool get(i64& value) {
        u64 bits = 0;
        if (!get(bits)) return false;
        value = std::bit_cast<i64>(bits);
        return true;
    }

    bool get(f32& value) {
        u32 bits = 0;
        if (!get(bits)) return false;
        value = std::bit_cast<f32>(bits);
        return std::isfinite(value);
    }

    bool get(FormationKind& value) {
        u8 raw = 0;
        if (!get(raw) || raw > static_cast<u8>(FormationKind::Custom)) return false;
        value = static_cast<FormationKind>(raw);
        return true;
    }

    bool get(bool& value) {
        u8 raw = 0;
        if (!get(raw) || raw > 1u) return false;
        value = raw != 0;
        return true;
    }

    bool get(Str& value) {
        u32 size = 0;
        if (!get(size)) return false;
        const auto text = input_.take(size);
        if (!text) return false;
        value.assign(reinterpret_cast<const char*>(text->data()), size);
        return true;
    }
};

// Keep the original quick-save prefix readable. Its old format ended after the JSON string.
bool diary_fields(auto& io, auto& diary) {
    auto& s = diary.slice;
    auto& p = s.player_pos;
    auto scalar = [&](auto& value) { return io(value); };
    return io(diary.schema_version, diary.checksum, s.area_id, s.area_width, s.area_height, p.x, p.y, p.z, s.zenny,
              diary.formation) &&
           io.list(s.inventory_items, [&](auto& item) { return io(item.first, item.second); }) &&
           io.list(diary.skill_notes, scalar) && io.list(diary.dragon_genes, scalar) && io(s.ecs_snapshot_json);
}

bool party_fields(auto& io, auto& diary, auto& mods) {
    auto stats = [&](auto& s) {
        return io(s.hp, s.max_hp, s.ap, s.max_ap, s.pwr, s.def, s.agl, s.intel, s.level) &&
               io.list(s.equipment, [&](auto& item) { return io(item.slot_id.hash, item.item_proto_id); });
    };
    auto training = [&](auto& app) {
        return io(app.master_id, app.levels_gained) &&
               io.list(app.claimed_skills, [&](auto& skill) { return io(skill); });
    };
    return io.list(diary.slice.party_stats, stats) && io.list(diary.apprenticeships, training) &&
           io.list(mods, [&](auto& mod) { return io(mod.first, mod.second); });
}

struct SavedMember {
    MemberName name;
    CharacterProgression progress;
    AbilityBook abilities;
};

bool session_fields(auto& io, auto& active, auto& members, auto& shop) {
    auto member = [&](auto& m) {
        auto& p = m.progress;
        return io(m.name.name, p.exp, p.poisoned, p.confused) &&
               io.list(m.abilities.learned_ids, [&](auto& id) { return io(id); });
    };
    return io(active) && io.list(members, member) && io(shop.shop_id.hash) &&
           io.list(shop.entries, [&](auto& item) { return io(item.proto_id, item.base_price, item.stock); });
}

bool valid_session(const SaveDiary& diary, u32 active, const std::vector<SavedMember>& members, const ShopStock& shop) {
    const auto& s = diary.slice;
    if (!s.ecs_snapshot_json.empty() || diary.schema_version != kSemanticSaveSchemaVersion || s.area_id.empty() ||
        s.area_width == 0 || s.area_height == 0 || s.zenny < 0 || s.player_pos.x < 0 || s.player_pos.z < 0 ||
        s.player_pos.x >= static_cast<f32>(s.area_width) || s.player_pos.z >= static_cast<f32>(s.area_height)) {
        return false;
    }
    if (active == 0 || active > members.size() || members.size() != s.party_stats.size() ||
        diary.apprenticeships.size() != members.size()) {
        return false;
    }
    if (std::ranges::any_of(members, [](const auto& m) { return m.progress.exp < 0; })) return false;
    if (std::ranges::any_of(s.party_stats, [](const auto& st) {
            return st.level == 0 || st.hp < 0 || st.max_hp <= 0 || st.ap < 0 || st.max_ap < 0;
        }))
        return false;
    if (std::ranges::any_of(shop.entries, [](const auto& item) { return item.base_price < 0 || item.stock < 0; })) {
        return false;
    }
    for (usize i = 0; i < s.inventory_items.size(); ++i) {
        if (s.inventory_items[i].second < 0) return false;
        if (i > 0 && s.inventory_items[i - 1].first >= s.inventory_items[i].first) return false;
    }
    return true;
}

void restore_members(Session& game, u32 active, std::vector<SavedMember>& members) {
    auto& registry = game.world.registry();
    auto& party = game.roster.active;
    for (usize i = 0; i < members.size(); ++i) {
        const auto actor = party[i];
        auto& m = members[i];
        registry.emplace<MemberName>(actor, std::move(m.name));
        registry.emplace<CharacterProgression>(actor, m.progress);
        registry.emplace<AbilityBook>(actor, std::move(m.abilities));
        registry.emplace<engine::sim::Transform>(actor, engine::sim::Transform{game.area.player_pos});
        registry.emplace<engine::sim::PrevTransform>(actor, engine::sim::PrevTransform{game.area.player_pos});
        for (const auto& item : registry.get<ActorStats>(actor).equipment) {
            game.world.relations().set_exclusive(actor, kRelEquippedIn, registry.create(), item.slot_id);
        }
    }
    game.roster.reserve.assign(party.begin() + active, party.end());
    party.resize(active);
}

} // namespace

std::vector<byte> serialize_save_diary_bytes(const SaveDiary& diary) {
    Writer out;
    const auto& blobs = diary.slice.mod_saves;
    std::vector<std::pair<StrView, StrView>> mods(blobs.begin(), blobs.end());
    std::ranges::sort(mods);

    if (!diary_fields(out, diary) || !party_fields(out, diary, mods)) return {};
    return std::move(out.bytes);
}

Opt<SaveDiary> deserialize_save_diary_bytes(ByteSpan bytes) {
    Reader in(bytes);
    SaveDiary diary;
    if (!diary_fields(in, diary)) return std::nullopt;
    if (in.remaining() == 0) return diary;

    std::vector<std::pair<Str, Str>> mods;
    if (!party_fields(in, diary, mods) || in.remaining() != 0) return std::nullopt;
    for (auto& [key, data] : mods) {
        if (!diary.slice.mod_saves.emplace(std::move(key), std::move(data)).second) return std::nullopt;
    }
    return diary;
}

std::vector<byte> write_diary(const Session& game) {
    if (game.roster.active.empty() || !std::in_range<u32>(game.roster.active.size())) return {};
    PartyRoster roster = game.roster;
    const auto active = static_cast<u32>(roster.active.size());
    roster.active.append_range(roster.reserve);
    roster.reserve.clear();

    const auto& reg = game.world.registry();
    std::vector<SavedMember> members;
    members.reserve(roster.active.size());
    for (const auto actor : roster.active) {
        if (!reg.valid(actor) || !reg.all_of<ActorStats>(actor)) return {};
        auto& m = members.emplace_back();
        if (const auto* name = reg.try_get<MemberName>(actor)) m.name = *name;
        if (const auto* progress = reg.try_get<CharacterProgression>(actor)) m.progress = *progress;
        if (const auto* book = reg.try_get<AbilityBook>(actor)) m.abilities = *book;
    }
    const auto diary = capture_save_diary(game.world, game.area, roster, game.inventory, game.notes, game.genes);
    if (!valid_session(diary, active, members, game.shop)) return {};
    const auto body = serialize_save_diary_bytes(diary);
    Writer out;
    if (body.empty() || !out(kDiaryMagic, kDiaryVersion) || !session_fields(out, active, members, game.shop)) return {};
    out.bytes.append_range(body);
    append_le(out.bytes, fnv1a64(ByteSpan{out.bytes}));
    return std::move(out.bytes);
}

bool read_diary(Session& game, ByteSpan bytes, const WorldMapGraph* map) {
    if (bytes.size() < sizeof(u64)) return false;
    const auto payload = bytes.first(bytes.size() - sizeof(u64));
    if (fnv1a64(payload) != foundation::base::load_le<u64>(bytes.data() + payload.size())) return false;

    Reader in(payload);
    u32 magic = 0;
    u32 version = 0;
    u32 active = 0;
    std::vector<SavedMember> members;
    ShopStock shop;
    if (!in(magic, version) || magic != kDiaryMagic || version != kDiaryVersion ||
        !session_fields(in, active, members, shop))
        return false;

    auto diary = deserialize_save_diary_bytes(payload.last(in.remaining()));
    if (!diary || !valid_session(*diary, active, members, shop)) return false;
    if (map && !map->nodes.contains(diary->slice.area_id)) return false;
    if (!restore_save_diary(game.world, std::move(*diary), game.area, game.roster, game.inventory, game.notes,
                            game.genes))
        return false;
    restore_members(game, active, members);
    game.shop = std::move(shop);
    return true;
}

} // namespace bof3
