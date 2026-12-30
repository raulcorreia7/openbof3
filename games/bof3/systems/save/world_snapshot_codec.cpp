// [bof3:save-game] Unified symmetric OBWS binary and JSON codecs for BOF3 SaveGame.
#include <bof3/assets/schema/serde.hpp>
#include <bof3/systems/save/world_snapshot.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/json/json.hpp>

#include <algorithm>
#include <array>
#include <optional>
#include <type_traits>

namespace bof3::save {
namespace {

using ::core::AppendLe;
using ::core::json::Value;
using ::core::json::Writer;
using ScenarioRowsArray = decltype(FlagBank::scenario_rows);

constexpr usize kHeaderBytes = sizeof(u32) * 4u; // magic, version, payload_size, payload_crc32
constexpr usize kHeaderVersionOffset = 4u;
constexpr usize kHeaderLengthOffset = 8u;
constexpr usize kHeaderCrcOffset = 12u;
constexpr usize kInitialPayloadReserve = 4096u;
constexpr usize kFieldActorWireBytes = 18u;
constexpr usize kBattleEnemyWireBytes = 44u;
constexpr usize kPartyMemberMinWireBytes = 124u;
constexpr usize kItemStackWireBytes = 7u;
constexpr usize kModBagEntryMinWireBytes = 30u;
constexpr usize kSavedIdCountWireBytes = 8u;
constexpr usize kSavedFairyRecordMinWireBytes = 21u;
constexpr usize kSavedVillageRoomWireBytes = 11u;
constexpr usize kSavedVillageExpeditionWireBytes = 20u;
constexpr usize kSavedVillageCopyOrderWireBytes = 21u;
constexpr usize kSavedVillageGiftWireBytes = 17u;

struct DecodeBudget {
    usize used = 0u;
    usize limit = kMaxSaveDecodeBudgetBytes;

    [[nodiscard]] bool Charge(usize bytes) noexcept {
        if (bytes > limit - used) return false;
        used += bytes;
        return true;
    }

    [[nodiscard]] bool ChargeArray(usize count, usize elem_size) noexcept {
        if (elem_size == 0u) return true;
        if (count > (limit - used) / elem_size) return false;
        used += count * elem_size;
        return true;
    }
};

[[nodiscard]] bool WithinJsonDepthLimit(StrView text, usize max_depth) noexcept {
    usize depth = 0u;
    bool in_string = false;
    bool escaped = false;
    for (const char ch : text) {
        if (in_string) {
            if (escaped) {
                escaped = false;
            } else if (ch == '\\') {
                escaped = true;
            } else if (ch == '"') {
                in_string = false;
            }
            continue;
        }
        if (ch == '"') {
            in_string = true;
        } else if (ch == '{' || ch == '[') {
            if (++depth > max_depth) return false;
        } else if ((ch == '}' || ch == ']') && depth > 0u) {
            --depth;
        }
    }
    return true;
}

// --- Symmetric SaveGame schema visitation (shared by OBWS binary & JSON codecs) ---

// The first OBWS revision stored hours and catalog keys in retail-width integers.
// JSON numbers are already independent of the on-disk binary width.
struct BinReader;

template <typename Legacy, typename Ar, typename T> void VisitWide(Ar& ar, const char* key, T& value) {
    if constexpr (std::is_same_v<Ar, BinReader>) {
        if (ar.version == 1u) {
            Legacy old{};
            ar.Field(key, old);
            value = old;
            return;
        }
    }
    ar.Field(key, value);
}

template <typename Ar> void VisitIDs(Ar& ar, const char* key, std::vector<u32>& values) {
    if constexpr (std::is_same_v<Ar, BinReader>) {
        if (ar.version == 1u) {
            std::vector<u16> old;
            ar.Vec(key, old, sizeof(u16));
            values.assign(old.begin(), old.end());
            return;
        }
    }
    ar.Vec(key, values, sizeof(u32));
}

template <typename Ar> bool IsLegacy(const Ar& ar) {
    if constexpr (std::is_same_v<Ar, BinReader>) return ar.version == 1u;
    return false;
}

template <typename Ar> void VisitFields(Ar& ar, PlayClock& c) {
    VisitWide<u8>(ar, "hours", c.hours);
    ar.Field("minutes", c.minutes);
    ar.Field("seconds", c.seconds);
    ar.Field("thirtieths", c.thirtieths);
}

template <typename Ar> void VisitFields(Ar& ar, GameRand& r) {
    ar.Field("retail_seed", r.retail_seed);
    ar.Field("sideband_seed", r.sideband_seed);
    ar.Field("rng_mode", r.rng_mode);
    if (!IsLegacy(ar)) {
        ar.Field("battle_mode", r.battle_mode);
        ar.FixedArray("world_state", r.world_state);
        ar.FixedArray("battle_state", r.battle_state);
    }
}

template <typename Ar> void VisitFields(Ar& ar, Config& c) {
    ar.Field("message_speed", c.message_speed);
    ar.Field("window_style", c.window_style);
    ar.Field("window_clut", c.window_clut);
    ar.Field("mono_sound", c.mono_sound);
    ar.Field("autorun", c.autorun);
    ar.Field("controller_preset", c.controller_preset);
    ar.Field("widescreen", c.widescreen);
    ar.Field("ui_backend", c.ui_backend);
}

template <typename Ar> void VisitFields(Ar& ar, FlagBank& f) {
    ar.ScenarioRows("scenario_rows", f.scenario_rows);
    ar.FixedArray("event_flags", f.event_flags);
    ar.FixedArray("chest_flags", f.chest_flags);
    ar.FixedArray("search_spot_flags", f.search_spot_flags);
    ar.FixedArray("encountered_enemies", f.encountered_enemies);
    ar.FixedArray("identified_enemies", f.identified_enemies);
    ar.FixedArray("learned_abilities", f.learned_abilities);
    ar.Field("found_genes", f.found_genes);
    ar.Vec("masters_met", f.masters_met, sizeof(u8));
    ar.Vec("masters_apprenticed", f.masters_apprenticed, sizeof(u8));
    ar.Bitset(f.extended_flags);
}

template <typename Ar> void VisitFields(Ar& ar, Progression& p) {
    ar.Field("chapter", p.chapter);
    ar.Field("battle_count", p.battle_count);
    ar.Field("total_zenny_earned", p.total_zenny_earned);
    ar.Field("chests_opened", p.chests_opened);
    ar.Field("search_spots_found", p.search_spots_found);
    ar.Field("fishing_sessions", p.fishing_sessions);
    ar.Field("fishing_rank", p.fishing_rank);
    ar.Field("master_battle_streak", p.master_battle_streak);
    ar.Field("fairy_count", p.fairy_count);
    ar.Field("fairy_culture", p.fairy_culture);
    ar.Field("fairy_job_progress", p.fairy_job_progress);
    ar.Field("desert_clock", p.desert.clock);
    ar.Field("desert_days", p.desert.days);
    ar.Field("desert_reserve", p.desert.reserve);
}

template <typename Ar> void VisitFields(Ar& ar, ModBagEntry& e) {
    ar.Field("mod_id", e.mod_id);
    ar.Field("key", e.key);
    ar.Field("value_kind", e.value_kind);
    ar.Field("bool_val", e.bool_val);
    ar.Field("int_val", e.int_val);
    ar.Field("float_val", e.float_val);
    ar.Field("str_val", e.str_val);
}

template <typename Ar> void VisitFields(Ar& ar, PartyMember& m) {
    ar.Field("character_id", m.character_id);
    ar.Field("name", m.name);
    ar.Field("age_stage", m.age_stage);
    ar.Field("joined", m.joined);
    ar.Field("active", m.active);
    ar.Field("is_leader", m.is_leader);
    ar.Field("level", m.level);
    ar.Field("exp", m.exp);
    ar.Field("hp", m.hp);
    ar.Field("max_hp", m.max_hp);
    ar.Field("ap", m.ap);
    ar.Field("max_ap", m.max_ap);
    ar.Field("power", m.power);
    ar.Field("defense", m.defense);
    ar.Field("agility", m.agility);
    ar.Field("intelligence", m.intelligence);
    ar.Field("willpower", m.willpower);
    ar.Field("status_mask", m.status_mask);
    ar.Field("fatigue", m.fatigue);
    VisitWide<u8>(ar, "master_id", m.master_id);
    VisitWide<u8>(ar, "master_level", m.master_level);
    ar.Field("master_special_reward_claimed", m.master_special_reward_claimed);
    VisitIDs(ar, "equip_slots", m.equip_slots);
    VisitIDs(ar, "learned_abilities", m.learned_abilities);
    VisitIDs(ar, "learned_enemy_skills", m.learned_enemy_skills);
    VisitIDs(ar, "spliced_genes", m.spliced_genes);
    ar.Field("dragon_transformed", m.dragon_transformed);
    VisitWide<u16>(ar, "dragon_form_id", m.dragon_form_id);
    if (!IsLegacy(ar)) {
        ar.FixedArray("elemental_resistances", m.elemental_resistances);
        ar.Vec("mod_entries", m.mod_entries, kModBagEntryMinWireBytes);
    }
}

template <typename Ar> void VisitFields(Ar& ar, ItemStack& st) {
    VisitWide<u16>(ar, "item_id", st.item_id);
    VisitWide<u8>(ar, "category", st.category);
    VisitWide<i32>(ar, "quantity", st.quantity);
    if (!IsLegacy(ar)) ar.Field("prototype_hash", st.prototype_hash);
}

template <typename Ar> void VisitFields(Ar& ar, Inventory& inv) {
    ar.Field("zenny", inv.zenny);
    ar.Vec("stacks", inv.stacks, kItemStackWireBytes);
    VisitIDs(ar, "vital_items", inv.vital_items);
    VisitIDs(ar, "ability_stock", inv.ability_stock);
}

template <typename Ar> void VisitFields(Ar& ar, FieldActor& a) {
    VisitWide<u16>(ar, "actor_id", a.actor_id);
    ar.Field("x_fixed", a.x_fixed);
    ar.Field("y_fixed", a.y_fixed);
    ar.Field("z_fixed", a.z_fixed);
    ar.Field("facing", a.facing);
    ar.Field("anim_id", a.anim_id);
    ar.Field("state", a.state);
    ar.Field("visible", a.visible);
}

template <typename Ar> void VisitFields(Ar& ar, FieldState& f) {
    VisitWide<u16>(ar, "area_id", f.area_id);
    ar.Field("area_slug", f.area_slug);
    ar.Field("player_x_fixed", f.player_x_fixed);
    ar.Field("player_y_fixed", f.player_y_fixed);
    ar.Field("player_z_fixed", f.player_z_fixed);
    ar.Field("player_facing", f.player_facing);
    ar.Field("camera_yaw_deg", f.camera_yaw_deg);
    ar.Field("camera_angle_12bit", f.camera_angle_12bit);
    ar.Field("encounter_gauge", f.encounter_gauge);
    ar.Field("step_counter", f.step_counter);
    VisitWide<u16>(ar, "return_area_id", f.return_area_id);
    ar.Field("return_x_fixed", f.return_x_fixed);
    ar.Field("return_y_fixed", f.return_y_fixed);
    ar.Field("return_pending", f.return_pending);
    ar.Vec("actors", f.actors, kFieldActorWireBytes);
}

template <typename Ar> void VisitFields(Ar& ar, BattleEnemy& e) {
    VisitWide<u16>(ar, "enemy_id", e.enemy_id);
    ar.Field("name", e.name);
    ar.Field("hp", e.hp);
    ar.Field("max_hp", e.max_hp);
    ar.Field("ap", e.ap);
    ar.Field("max_ap", e.max_ap);
    ar.Field("status_mask", e.status_mask);
    ar.Field("ai_phase", e.ai_phase);
    ar.Field("alive", e.alive);
}

template <typename Ar> void VisitFields(Ar& ar, BattleState& b) {
    ar.Field("in_battle", b.in_battle);
    VisitWide<u16>(ar, "encounter_id", b.encounter_id);
    ar.Field("turn_number", b.turn_number);
    ar.Field("phase", b.phase);
    ar.Field("active_actor_index", b.active_actor_index);
    ar.Field("command_cursor", b.command_cursor);
    ar.Field("target_cursor", b.target_cursor);
    ar.Field("pending_exp", b.pending_exp);
    ar.Field("pending_zenny", b.pending_zenny);
    VisitIDs(ar, "pending_drops", b.pending_drops);
    ar.Vec("turn_queue", b.turn_queue, sizeof(u8));
    ar.Vec("enemies", b.enemies, kBattleEnemyWireBytes);
}

template <typename Ar> void VisitFields(Ar& ar, ScriptVmState& vm) {
    VisitWide<u16>(ar, "scenario_id", vm.scenario_id);
    ar.Field("scene_step", vm.scene_step);
    ar.Field("scene_substep", vm.scene_substep);
    ar.Field("scene_event_timer", vm.scene_event_timer);
    ar.FixedArray("script_vars", vm.script_vars);
    ar.Field("vm_pc", vm.vm_pc);
    ar.Field("vm_wait_ticks", vm.vm_wait_ticks);
    ar.Vec("vm_call_stack", vm.vm_call_stack, sizeof(u32));
    ar.Field("active_dialogue_id", vm.active_dialogue_id);
    ar.Field("active_dialogue_cursor", vm.active_dialogue_cursor);
}

template <typename Ar> void VisitFields(Ar& ar, SavedIdCount& p) {
    ar.Field("id", p.id);
    ar.Field("value", p.value);
}

template <typename Ar> void VisitFields(Ar& ar, SavedFishingState& f) {
    ar.Field("initialized", f.initialized);
    ar.Vec("record_cm", f.record_cm, kSavedIdCountWireBytes);
    ar.Vec("fish_bag", f.fish_bag, kSavedIdCountWireBytes);
    ar.Field("total_points", f.total_points);
    ar.Field("coins", f.coins);
    ar.Field("snaps", f.snaps);
    ar.Field("escapes", f.escapes);
    ar.Field("trades_completed", f.trades_completed);
    ar.Field("selected_rod_id", f.selected_rod_id);
    ar.Field("selected_lure_id", f.selected_lure_id);
}

template <typename Ar> void VisitFields(Ar& ar, SavedFairyRecord& f) {
    ar.Field("id", f.id);
    ar.Field("name", f.name);
    ar.Field("hunting", f.hunting);
    ar.Field("strength", f.strength);
    ar.Field("business", f.business);
    ar.Field("intelligence", f.intelligence);
    ar.Field("energy", f.energy);
    ar.Field("job", f.job);
    ar.Field("assigned_room", f.assigned_room);
}

template <typename Ar> void VisitFields(Ar& ar, SavedVillageRoom& r) {
    ar.Field("index", r.index);
    ar.Field("zone", r.zone);
    ar.Field("kind", r.kind);
    ar.Field("level", r.level);
    ar.Field("built", r.built);
}

template <typename Ar> void VisitFields(Ar& ar, SavedVillageExpedition& e) {
    ar.Field("fairy_id", e.fairy_id);
    ar.Field("tier", e.tier);
    ar.Field("ticks_remaining", e.ticks_remaining);
    ar.Field("completed", e.completed);
    ar.Field("succeeded", e.succeeded);
    ar.Field("reward_claimed", e.reward_claimed);
    ar.Field("reward_item_id", e.reward_item_id);
    ar.Field("reward_category", e.reward_category);
}

template <typename Ar> void VisitFields(Ar& ar, SavedVillageCopyOrder& o) {
    ar.Field("room_index", o.room_index);
    ar.Field("item_id", o.item_id);
    ar.Field("item_price", o.item_price);
    ar.Field("ticks_remaining", o.ticks_remaining);
    ar.Field("copies", o.copies);
    ar.Field("ready", o.ready);
}

template <typename Ar> void VisitFields(Ar& ar, SavedVillageGift& g) {
    ar.Field("id", g.id);
    ar.Field("threshold_battles", g.threshold_battles);
    ar.Field("reward_item_id", g.reward_item_id);
    ar.Field("reward_category", g.reward_category);
    ar.Field("claimed", g.claimed);
}

template <typename Ar> void VisitFields(Ar& ar, SavedFairyVillageState& v) {
    ar.Field("initialized", v.initialized);
    ar.Vec("roster", v.roster, kSavedFairyRecordMinWireBytes);
    ar.Vec("rooms", v.rooms, kSavedVillageRoomWireBytes);
    ar.Vec("active_expeditions", v.active_expeditions, kSavedVillageExpeditionWireBytes);
    ar.Vec("copy_orders", v.copy_orders, kSavedVillageCopyOrderWireBytes);
    ar.Vec("gifts", v.gifts, kSavedVillageGiftWireBytes);
    ar.Vec("unlocked_artworks", v.unlocked_artworks, sizeof(u32));
    ar.Field("food_stock", v.food_stock);
    ar.Field("uncleared_lots", v.uncleared_lots);
    ar.Field("build_progress", v.build_progress);
    ar.Field("culture", v.culture);
    ar.Field("total_battles", v.total_battles);
    ar.Field("casino_coins", v.casino_coins);
    ar.Field("jukebox_track", v.jukebox_track);
    ar.Field("vanilla_cap", v.vanilla_cap);
}

template <typename Ar> void VisitFields(Ar& ar, PersistentMinigameState& mg) {
    ar.Obj("fishing", mg.fishing);
    ar.Obj("fairy_village", mg.fairy_village);
    ar.Vec("skill_notes", mg.skill_notes, sizeof(u32));
    ar.Field("unlocked_formations_mask", mg.unlocked_formations_mask);
    ar.Field("battles_without_rest", mg.battles_without_rest);
    ar.Field("hachio_food_mask", mg.hachio_food_mask);
    ar.Field("selected_build_room_kind", mg.selected_build_room_kind);
    ar.Field("selected_copy_item_index", mg.selected_copy_item_index);
    ar.Field("casino_numbers_guess", mg.casino_numbers_guess);
}

template <typename Ar> void VisitFields(Ar& ar, SaveGame& g) {
    ar.Field("game_mode", g.game_mode);
    ar.Field("return_mode", g.return_mode);
    ar.Field("hero_name", g.hero_name);
    ar.Field("tick_count", g.tick_count);
    ar.Field("save_count", g.save_count);
    ar.Obj("play_clock", g.play_clock);
    ar.Obj("rng", g.rng);
    ar.Obj("config", g.config);
    ar.Obj("flags", g.flags);
    ar.Obj("progression", g.progression);
    ar.Vec("party", g.party, kPartyMemberMinWireBytes);
    ar.Obj("inventory", g.inventory);
    ar.Obj("field", g.field);
    ar.Obj("battle", g.battle);
    ar.Obj("vm", g.vm);
    if (!IsLegacy(ar)) {
        ar.Obj("celerity_timer", g.celerity_timer);
        ar.Obj("bonebreak_timer", g.bonebreak_timer);
        ar.Vec("flag_variables", g.flag_variables, sizeof(i32));
        ar.Vec("retail_payload", g.retail_payload, sizeof(u8));
        ar.Field("return_facing", g.return_facing);
        if constexpr (requires { ar.Remaining(); }) {
            if (ar.Remaining() > 0u) ar.Vec("mod_state_bytes", g.mod_state_bytes, sizeof(u8));
            if (ar.Remaining() > 0u) ar.Obj("minigames", g.minigames);
        } else {
            ar.Vec("mod_state_bytes", g.mod_state_bytes, sizeof(u8));
            ar.Obj("minigames", g.minigames);
        }
    }
}

// --- Binary archive adapters (wrapping bof3::serde::BinaryWriter / BinaryReader) ---

struct BinWriter {
    serde::BinaryWriter w;

    template <typename T> void Field(const char*, const T& v) {
        if constexpr (std::is_same_v<T, Str>) {
            w.String(v);
        } else if constexpr (std::is_arithmetic_v<T> || std::is_enum_v<T>) {
            w.Scalar(v);
        } else {
            VisitFields(*this, const_cast<T&>(v));
        }
    }

    template <typename T> void Obj(const char*, const T& v) { VisitFields(*this, const_cast<T&>(v)); }

    template <typename T, usize N> void FixedArray(const char*, const std::array<T, N>& arr) {
        if constexpr (sizeof(T) == 1u) {
            w.Bytes(ByteSpan{reinterpret_cast<const byte*>(arr.data()), arr.size()});
        } else {
            for (const T x : arr) w.Scalar(x);
        }
    }

    void ScenarioRows(const char*, const ScenarioRowsArray& rows) {
        for (const auto& row : rows) {
            w.Bytes(ByteSpan{reinterpret_cast<const byte*>(row.data()), row.size()});
        }
    }

    template <typename T> void Vec(const char*, const std::vector<T>& v, usize) {
        w.Scalar(static_cast<u32>(v.size()));
        for (const auto& x : v) Field("", x);
    }

    void Bitset(const DynamicBitset& bs) {
        w.Scalar(static_cast<u32>(bs.size()));
        w.Scalar(static_cast<u32>(bs.Count()));
        for (const usize bit : bs) w.Scalar(static_cast<u32>(bit));
    }
};

struct BinReader {
    serde::BinaryReader r;
    u32 version;
    DecodeBudget budget{};

    [[nodiscard]] usize Remaining() const noexcept { return r.in.size() - r.pos; }

    template <typename T> void Field(const char*, T& v) {
        if (!r.ok) return;
        if constexpr (std::is_same_v<T, Str>) {
            u32 len = 0u;
            if (!r.Scalar(len) || len > Remaining() || !budget.Charge(len)) {
                r.ok = false;
                return;
            }
            v.assign(reinterpret_cast<const char*>(r.in.data() + r.pos), len);
            r.pos += len;
        } else if constexpr (std::is_same_v<T, bool>) {
            u8 b = 0u;
            if (!r.Scalar(b)) return;
            v = b != 0u;
        } else if constexpr (std::is_arithmetic_v<T> || std::is_enum_v<T>) {
            (void)r.Scalar(v);
        } else {
            VisitFields(*this, v);
        }
    }

    template <typename T> void Obj(const char*, T& v) {
        if (r.ok) VisitFields(*this, v);
    }

    template <typename T, usize N> void FixedArray(const char*, std::array<T, N>& arr) {
        if (!r.ok) return;
        if constexpr (sizeof(T) == 1u) {
            (void)r.Bytes(reinterpret_cast<byte*>(arr.data()), arr.size());
        } else {
            for (T& x : arr) {
                if (!r.Scalar(x)) return;
            }
        }
    }

    void ScenarioRows(const char*, ScenarioRowsArray& rows) {
        for (auto& row : rows) {
            if (!r.Bytes(reinterpret_cast<byte*>(row.data()), row.size())) return;
        }
    }

    template <typename T> void Vec(const char*, std::vector<T>& v, usize min_wire_bytes) {
        if (!r.ok) return;
        u32 count = 0u;
        if (!r.Scalar(count) || static_cast<usize>(count) > Remaining() / min_wire_bytes ||
            !budget.ChargeArray(count, sizeof(T))) {
            r.ok = false;
            return;
        }
        v.resize(count);
        for (auto& x : v) {
            Field("", x);
            if (!r.ok) return;
        }
    }

    void Bitset(DynamicBitset& bs) {
        if (!r.ok) return;
        u32 bit_count = 0u;
        u32 set_count = 0u;
        if (!r.Scalar(bit_count) || !r.Scalar(set_count)) return;
        if (bit_count > kMaxExtendedFlagBits || static_cast<usize>(set_count) > Remaining() / sizeof(u32)) {
            r.ok = false;
            return;
        }
        const usize bitmap_bytes = (static_cast<usize>(bit_count) + 7u) / 8u;
        if (!budget.Charge(bitmap_bytes) || !budget.ChargeArray(set_count, sizeof(u32))) {
            r.ok = false;
            return;
        }
        bs.clear();
        bs.resize(bit_count, false);
        for (u32 i = 0u; i < set_count; ++i) {
            u32 idx = 0u;
            if (!r.Scalar(idx) || idx >= bit_count) {
                r.ok = false;
                return;
            }
            bs.Set(idx, true);
        }
    }
};

// --- JSON archive adapters ---

struct JsonWriter {
    Writer w;

    explicit JsonWriter(usize reserve_bytes) : w(reserve_bytes) {}

    template <typename T> void Field(StrView key, const T& v) {
        if (!key.empty()) w.Key(key);
        if constexpr (std::is_same_v<T, Str> || std::is_arithmetic_v<T>) {
            w.value(v);
        } else {
            w.BeginObject();
            VisitFields(*this, const_cast<T&>(v));
            w.EndObject();
        }
    }

    template <typename T> void Obj(StrView key, const T& v) {
        w.Key(key).BeginObject();
        VisitFields(*this, const_cast<T&>(v));
        w.EndObject();
    }

    template <typename T, usize N> void FixedArray(StrView key, const std::array<T, N>& arr) {
        w.Key(key).BeginArray();
        for (const T x : arr) w.value(x);
        w.EndArray();
    }

    void ScenarioRows(StrView key, const ScenarioRowsArray& rows) {
        w.Key(key).BeginArray();
        for (const auto& row : rows) {
            w.BeginArray();
            for (const u8 x : row) w.value(x);
            w.EndArray();
        }
        w.EndArray();
    }

    template <typename T> void Vec(StrView key, const std::vector<T>& v, usize) {
        w.Key(key).BeginArray();
        for (const auto& x : v) Field("", x);
        w.EndArray();
    }

    void Bitset(const DynamicBitset& bs) {
        w.Key("extended_flags_size").value(static_cast<u64>(bs.size()));
        w.Key("extended_flags_set").BeginArray();
        for (const usize bit : bs) w.value(bit);
        w.EndArray();
    }
};

struct JsonReader {
    const Value* cur = nullptr;
    DecodeBudget budget{};
    bool ok = true;

    template <typename T> void ReadScalar(const Value& node, T& out) noexcept {
        if constexpr (std::is_same_v<T, bool>) {
            if (const auto b = node.AsBool()) out = *b;
        } else if constexpr (std::is_floating_point_v<T>) {
            if (const auto d = node.AsF64()) out = static_cast<T>(*d);
        } else if constexpr (std::is_signed_v<T>) {
            if (const auto i = node.AsI64()) out = static_cast<T>(*i);
        } else {
            if (const auto u = node.AsU64()) out = static_cast<T>(*u);
        }
    }

    template <typename T> void Field(StrView key, T& v) {
        if (!ok || cur == nullptr) return;
        const Value* node = key.empty() ? cur : cur->find(key);
        if (node == nullptr) return;
        if constexpr (std::is_same_v<T, Str>) {
            if (const auto s = node->AsString()) {
                if (!budget.Charge(s->size())) {
                    ok = false;
                    return;
                }
                v = Str{*s};
            }
        } else if constexpr (std::is_arithmetic_v<T>) {
            ReadScalar(*node, v);
        } else {
            if (!node->IsObject()) return;
            const Value* prev = cur;
            cur = node;
            VisitFields(*this, v);
            cur = prev;
        }
    }

    template <typename T> void Obj(StrView key, T& v) { Field(key, v); }

    template <typename T, usize N> void FixedArray(StrView key, std::array<T, N>& arr) {
        if (!ok || cur == nullptr) return;
        const Value* node = cur->find(key);
        const auto* json_arr = node != nullptr ? node->AsArray() : nullptr;
        if (json_arr == nullptr) return;
        const usize count = std::min(N, json_arr->size());
        for (usize i = 0u; i < count; ++i) ReadScalar((*json_arr)[i], arr[i]);
    }

    void ScenarioRows(StrView key, ScenarioRowsArray& rows) {
        if (!ok || cur == nullptr) return;
        const Value* node = cur->find(key);
        const auto* json_arr = node != nullptr ? node->AsArray() : nullptr;
        if (json_arr == nullptr) return;
        const usize rcount = std::min(rows.size(), json_arr->size());
        for (usize r = 0u; r < rcount; ++r) {
            if (const auto* row_arr = (*json_arr)[r].AsArray()) {
                const usize ccount = std::min(rows[r].size(), row_arr->size());
                for (usize c = 0u; c < ccount; ++c) ReadScalar((*row_arr)[c], rows[r][c]);
            }
        }
    }

    template <typename T> void Vec(StrView key, std::vector<T>& v, usize) {
        if (!ok || cur == nullptr) return;
        v.clear();
        const Value* node = cur->find(key);
        const auto* arr = node != nullptr ? node->AsArray() : nullptr;
        if (arr == nullptr) return;
        if (!budget.ChargeArray(arr->size(), sizeof(T))) {
            ok = false;
            return;
        }
        v.reserve(arr->size());
        for (const auto& elem : *arr) {
            if constexpr (std::is_arithmetic_v<T>) {
                if constexpr (std::is_signed_v<T>) {
                    if (const auto i = elem.AsI64()) v.push_back(static_cast<T>(*i));
                } else {
                    if (const auto u = elem.AsU64()) v.push_back(static_cast<T>(*u));
                }
            } else {
                if (!elem.IsObject()) continue;
                T item{};
                const Value* prev = cur;
                cur = &elem;
                VisitFields(*this, item);
                cur = prev;
                if (!ok) return;
                v.push_back(std::move(item));
            }
        }
    }

    void Bitset(DynamicBitset& bs) {
        if (!ok || cur == nullptr) return;
        u64 ext_size = 0u;
        Field("extended_flags_size", ext_size);
        if (ext_size > kMaxExtendedFlagBits) {
            ok = false;
            return;
        }
        const usize bitmap_bytes = (static_cast<usize>(ext_size) + 7u) / 8u;
        if (!budget.Charge(bitmap_bytes)) {
            ok = false;
            return;
        }
        bs.clear();
        bs.resize(static_cast<usize>(ext_size), false);
        if (const auto* set_v = cur->find("extended_flags_set"); set_v && set_v->AsArray()) {
            for (const auto& elem : *set_v->AsArray()) {
                if (const auto bit = elem.AsU64(); bit && *bit < bs.size()) {
                    bs.Set(static_cast<usize>(*bit), true);
                }
            }
        }
    }
};

} // namespace

std::vector<byte> SerializeSaveGame(const SaveGame& game) {
    std::vector<byte> payload;
    payload.reserve(kInitialPayloadReserve);
    BinWriter ar{serde::BinaryWriter{payload}};
    VisitFields(ar, const_cast<SaveGame&>(game));

    std::vector<byte> out;
    out.reserve(kHeaderBytes + payload.size());
    AppendLe<u32>(out, kWorldSnapshotMagic);
    AppendLe<u32>(out, kWorldSnapshotVersion);
    AppendLe<u32>(out, static_cast<u32>(payload.size()));
    AppendLe<u32>(out, ::core::Crc32(ByteSpan{payload}));
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

Expected<SaveGame, SaveError> DeserializeSaveGame(ByteSpan bytes) {
    if (bytes.size() > kMaxWorldSnapshotBytes) return std::unexpected(SaveError::Malformed);
    if (bytes.size() < kHeaderBytes) return std::unexpected(SaveError::Truncated);
    const u32 magic = ::core::LoadLe<u32>(bytes.data() + 0u);
    const u32 version = ::core::LoadLe<u32>(bytes.data() + kHeaderVersionOffset);
    const u32 payload_len = ::core::LoadLe<u32>(bytes.data() + kHeaderLengthOffset);
    const u32 expected_crc = ::core::LoadLe<u32>(bytes.data() + kHeaderCrcOffset);

    if (magic != kWorldSnapshotMagic) return std::unexpected(SaveError::InvalidMagic);
    if (version != 1u && version != kWorldSnapshotVersion) return std::unexpected(SaveError::UnsupportedVersion);
    if (static_cast<usize>(payload_len) != bytes.size() - kHeaderBytes) {
        return std::unexpected(SaveError::Truncated);
    }

    const ByteSpan payload = bytes.subspan(kHeaderBytes, payload_len);
    if (::core::Crc32(payload) != expected_crc) return std::unexpected(SaveError::ChecksumMismatch);

    BinReader ar{serde::BinaryReader{payload}, version};
    SaveGame game{};
    VisitFields(ar, game);
    if (!ar.r.ok || ar.Remaining() != 0u) return std::unexpected(SaveError::Malformed);
    return game;
}

Str ToJSON(const SaveGame& game) {
    JsonWriter ar{kInitialPayloadReserve};
    ar.w.BeginObject();
    ar.w.Key("format").value("bof3_save_json");
    ar.w.Key("version").value(kWorldSnapshotVersion);
    VisitFields(ar, const_cast<SaveGame&>(game));
    ar.w.EndObject();
    return ar.w.Take();
}

Expected<SaveGame, SaveError> FromJSON(StrView json_text) {
    if (json_text.size() > kMaxWorldSnapshotBytes || !WithinJsonDepthLimit(json_text, kMaxSaveJsonDepth)) {
        return std::unexpected(SaveError::Malformed);
    }
    auto parsed = ::core::json::ParseText(json_text);
    if (!parsed || !parsed->IsObject()) return std::unexpected(SaveError::Malformed);
    const Value& root = *parsed;
    if (const auto* fmt = root.find("format")) {
        const auto fmt_str = fmt->AsString();
        if (!fmt_str || *fmt_str != "bof3_save_json") return std::unexpected(SaveError::InvalidMagic);
    }
    const auto* ver = root.find("version");
    const auto ver_num = ver != nullptr ? ver->AsU64() : std::nullopt;
    if (!ver_num) return std::unexpected(SaveError::Malformed);
    if (*ver_num != 1u && *ver_num != kWorldSnapshotVersion) return std::unexpected(SaveError::UnsupportedVersion);

    JsonReader ar{&root};
    SaveGame game{};
    VisitFields(ar, game);
    if (!ar.ok) return std::unexpected(SaveError::Malformed);
    return game;
}

} // namespace bof3::save
