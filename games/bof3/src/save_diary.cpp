#include "save_diary.hpp"

#include <bof3/enhanced_services.hpp>
#include <engine/sim/snapshot.hpp>
#include <foundation/base/bytes.hpp>
#include <foundation/base/hash.hpp>

#include "session.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <concepts>
#include <type_traits>

namespace bof3 {
namespace {

using foundation::base::append_le;
using foundation::base::fnv1a64;

// The on-disk envelope checks the complete payload against accidental corruption.
// It never loads an EnTT memory image or externally supplied entity identifiers.
constexpr u32 kDiaryMagic = 0x52414944u; // DIAR
constexpr u32 kDiaryVersion = 6u;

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

    bool put(i32 value) { return put(std::bit_cast<u32>(value)); }
    bool put(i64 value) { return put(std::bit_cast<u64>(value)); }
    bool put(f32 value) { return std::isfinite(value) && put(std::bit_cast<u32>(value)); }
    bool put(f64 value) { return std::isfinite(value) && put(std::bit_cast<u64>(value)); }
    bool put(Opt<u32> value) { return put(value.has_value()) && (!value || put(*value)); }
    bool put(Opt<f32> value) { return put(value.has_value()) && (!value || put(*value)); }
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
        constexpr usize minimum = std::min(sizeof(values.front()), sizeof(u32));
        if (!get(count) || count > remaining() / minimum) return false;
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

    template <class T>
        requires(std::signed_integral<T> || std::floating_point<T>)
    bool get(T& value) {
        std::conditional_t<sizeof(T) == 4, u32, u64> bits = 0;
        if (!get(bits)) return false;
        value = std::bit_cast<T>(bits);
        if constexpr (std::floating_point<T>) return std::isfinite(value);
        return true;
    }

    bool get(Opt<u32>& value) {
        bool present = false;
        if (!get(present)) return false;
        value.reset();
        return !present || get(value.emplace());
    }

    bool get(Opt<f32>& value) {
        bool present = false;
        if (!get(present)) return false;
        value.reset();
        return !present || get(value.emplace());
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
    Opt<u32> appearance;
    CharacterProgression progress;
    AbilityBook abilities;
};

bool session_fields(auto& io, auto& active, auto& members, auto& shop, u32 version) {
    auto member = [&](auto& m) {
        auto& p = m.progress;
        return io(m.name.name) && (version < 3 || io(m.name.alias)) && (version < 4 || io(m.appearance)) &&
               io(p.exp, p.poisoned, p.confused) && io.list(m.abilities.learned_ids, [&](auto& id) { return io(id); });
    };
    return io(active) && io.list(members, member) && io(shop.shop_id.hash) &&
           io.list(shop.entries, [&](auto& item) { return io(item.proto_id, item.base_price, item.stock); });
}

bool campaign_fields(auto& io, auto& flags, auto& progress, auto& clock, auto& dispatch, auto& story) {
    auto scalar = [&](auto& value) { return io(value); };
    auto point = [&](auto& entry) {
        auto& p = entry.position;
        return io(entry.area_id, p.x, p.y, p.z) && !entry.area_id.empty();
    };
    return io(clock.total_seconds, clock.total_ticks) && clock.total_seconds >= 0 &&
           io.list(flags, [&](auto& flag) { return io(flag.first.hash, flag.second); }) &&
           io(progress.chapter_index, progress.active_scenario_id) && io.list(progress.completed_scenarios, scalar) &&
           io.list(dispatch.return_stack, point) && io.list(dispatch.gene_banners_shown, scalar) &&
           io(dispatch.inn_rests, story.chapter, story.scene, story.step, story.scenario) &&
           io.list(story.conditions, scalar);
}

bool camera_fields(auto& io, Opt<f32>& yaw, Opt<f32>& distance, Vec3& facing) {
    return io(yaw, distance, facing.x, facing.y, facing.z);
}

bool write_runtime_v6(Writer& out, const FieldStory& story, const engine::core::RngHub& rng) {
    for (const i32 v : story.script_vars) {
        if (!out(v)) return false;
    }
    const auto streams = rng.serialize_streams();
    if (!out(rng.master_seed())) return false;
    return out.list(streams, [&](const engine::core::RngHub::StreamEntry& entry) {
        if (!out(entry.first.hash)) return false;
        for (const byte b : entry.second) {
            if (!out(std::to_integer<u8>(b))) return false;
        }
        return true;
    });
}

bool read_runtime_v6(Reader& in, FieldStory& story, engine::core::RngHub& rng) {
    for (i32& v : story.script_vars) {
        if (!in(v)) return false;
    }
    u64 master_seed = 0;
    if (!in(master_seed)) return false;
    std::vector<engine::core::RngHub::StreamEntry> entries;
    const bool ok = in.list(entries, [&](engine::core::RngHub::StreamEntry& entry) {
        if (!in(entry.first.hash)) return false;
        for (byte& b : entry.second) {
            u8 raw = 0;
            if (!in(raw)) return false;
            b = static_cast<byte>(raw);
        }
        return true;
    });
    return ok && rng.deserialize_streams(master_seed, entries);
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
        if (m.appearance) registry.emplace<FieldAppearance>(actor, *m.appearance);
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
        if (const auto* appearance = reg.try_get<FieldAppearance>(actor)) m.appearance = appearance->character;
        if (const auto* progress = reg.try_get<CharacterProgression>(actor)) m.progress = *progress;
        if (const auto* book = reg.try_get<AbilityBook>(actor)) m.abilities = *book;
    }
    const auto diary = capture_save_diary(game.world, game.area, roster, game.inventory, game.notes, game.genes);
    if (!valid_session(diary, active, members, game.shop)) return {};
    const auto body = serialize_save_diary_bytes(diary);
    std::vector<std::pair<StrId, i32>> flags(game.flags.values.begin(), game.flags.values.end());
    std::ranges::sort(flags);
    Writer out;
    if (body.empty() || !out(kDiaryMagic, kDiaryVersion) ||
        !session_fields(out, active, members, game.shop, kDiaryVersion))
        return {};
    if (!campaign_fields(out, flags, game.progress, game.clock, game.dispatch, game.story)) return {};
    Opt<f32> camera_yaw = game.area.camera_yaw;
    Opt<f32> camera_distance = game.area.camera_distance;
    Vec3 facing = game.area.facing;
    if (!camera_fields(out, camera_yaw, camera_distance, facing)) return {};
    if (!write_runtime_v6(out, game.story, game.rng)) return {};
    out.bytes.append_range(body);
    append_le(out.bytes, fnv1a64(ByteSpan{out.bytes}));
    return std::move(out.bytes);
}

bool read_diary(Session& game, ByteSpan bytes, const WorldMapGraph* map) {
    // Transparently decompress Zstd-compressed "SNPZ" save envelopes while staying 100% compatible with raw "DIAR".
    std::vector<byte> inflated;
    if (bytes.size() >= 8u && foundation::base::load_le<u32>(bytes.data()) == 0x5A504E53u) {
        auto raw = engine::sim::decompress_snapshot_bytes(bytes);
        if (!raw) return false;
        inflated = std::move(*raw);
        bytes = ByteSpan{inflated.data(), inflated.size()};
    }
    if (bytes.size() < sizeof(u64)) return false;
    const auto payload = bytes.first(bytes.size() - sizeof(u64));
    if (fnv1a64(payload) != foundation::base::load_le<u64>(bytes.data() + payload.size())) return false;

    Reader in(payload);
    u32 magic = 0;
    u32 version = 0;
    u32 active = 0;
    std::vector<SavedMember> members;
    ShopStock shop;
    if (!in(magic, version) || magic != kDiaryMagic || version == 0 || version > kDiaryVersion ||
        !session_fields(in, active, members, shop, version))
        return false;

    // The first envelope had no campaign section. Loading it starts with fresh story state.
    FlagStore flags;
    ScenarioProgress progress;
    PlayClock clock;
    SceneDispatch dispatch;
    FieldStory story;
    if (version >= 2) {
        std::vector<std::pair<StrId, i32>> entries;
        if (!campaign_fields(in, entries, progress, clock, dispatch, story)) return false;
        for (const auto& [key, value] : entries) {
            if (!flags.values.emplace(key, value).second) return false;
        }
        for (const auto& point : dispatch.return_stack) {
            if (map && !map->nodes.contains(point.area_id)) return false;
        }
    }

    Opt<f32> camera_yaw;
    Opt<f32> camera_distance;
    Vec3 facing{0.0f, 0.0f, 1.0f};
    if (version >= 5) {
        if (!camera_fields(in, camera_yaw, camera_distance, facing)) return false;
        if (camera_distance && (*camera_distance < 4.0f || *camera_distance > 30.0f)) return false;
    }

    engine::core::RngHub rng{0xB0F3'0002ULL};
    if (version >= 6) {
        if (!read_runtime_v6(in, story, rng)) return false;
    }

    auto diary = deserialize_save_diary_bytes(payload.last(in.remaining()));
    if (!diary || !valid_session(*diary, active, members, shop)) return false;
    if (map && !map->nodes.contains(diary->slice.area_id)) return false;
    if (!restore_save_diary(game.world, std::move(*diary), game.area, game.roster, game.inventory, game.notes,
                            game.genes))
        return false;
    game.area.camera_yaw = camera_yaw;
    game.area.camera_distance = camera_distance;
    game.area.facing = facing;
    restore_members(game, active, members);
    game.shop = std::move(shop);
    game.flags = std::move(flags);
    game.progress = std::move(progress);
    game.clock = clock;
    game.dispatch = std::move(dispatch);
    game.story = std::move(story);
    game.rng = std::move(rng);
    return true;
}

Opt<DiarySummary> peek_diary_summary(ByteSpan bytes) {
    std::vector<byte> inflated;
    if (bytes.size() >= 8u && foundation::base::load_le<u32>(bytes.data()) == 0x5A504E53u) {
        auto raw = engine::sim::decompress_snapshot_bytes(bytes);
        if (!raw) return std::nullopt;
        inflated = std::move(*raw);
        bytes = ByteSpan{inflated.data(), inflated.size()};
    }
    if (bytes.size() < sizeof(u64)) return std::nullopt;
    const auto payload = bytes.first(bytes.size() - sizeof(u64));
    if (fnv1a64(payload) != foundation::base::load_le<u64>(bytes.data() + payload.size())) return std::nullopt;

    Reader in(payload);
    u32 magic = 0;
    u32 version = 0;
    u32 active = 0;
    std::vector<SavedMember> members;
    ShopStock shop;
    if (!in(magic, version) || magic != kDiaryMagic || version == 0 || version > kDiaryVersion ||
        !session_fields(in, active, members, shop, version))
        return std::nullopt;

    ScenarioProgress progress;
    PlayClock clock;
    SceneDispatch dispatch;
    FieldStory story;
    if (version >= 2) {
        std::vector<std::pair<StrId, i32>> entries;
        if (!campaign_fields(in, entries, progress, clock, dispatch, story)) return std::nullopt;
    }
    if (version >= 5) {
        Opt<f32> camera_yaw;
        Opt<f32> camera_distance;
        Vec3 facing{};
        if (!camera_fields(in, camera_yaw, camera_distance, facing)) return std::nullopt;
    }
    if (version >= 6) {
        engine::core::RngHub rng{0xB0F3'0002ULL};
        if (!read_runtime_v6(in, story, rng)) return std::nullopt;
    }
    const auto diary = deserialize_save_diary_bytes(payload.last(in.remaining()));
    if (!diary || !valid_session(*diary, active, members, shop)) return std::nullopt;

    DiarySummary summary{};
    summary.leader_name = members.front().name.display();
    summary.leader_level = diary->slice.party_stats.front().level;
    summary.chapter = progress.chapter_index;
    summary.area_id = diary->slice.area_id;
    summary.zenny = diary->slice.zenny;
    summary.play_seconds = clock.total_seconds;
    summary.party_count = static_cast<u32>(members.size());
    return summary;
}

} // namespace bof3
