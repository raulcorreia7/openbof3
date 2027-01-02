#include <bof3/view/modern_game_session.hpp>
#include <engine/core/bytes.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <limits>
#include <type_traits>
#include <utility>
#include <vector>

namespace bof3::view {

namespace {

inline constexpr u32 kFlagFieldMotion = 1u << 1u;
constexpr usize kVersionOffset = sizeof(u32);
constexpr usize kFlagsOffset = kVersionOffset + sizeof(u32);
constexpr usize kPayloadSizeOffset = kFlagsOffset + sizeof(u32);
constexpr usize kPrefixBytes = kPayloadSizeOffset + sizeof(u32);
constexpr usize kHeaderBytes = kPrefixBytes + ::core::kSha256DigestSize;
inline constexpr usize kMaxVecCount = 131072u;
inline constexpr usize kMaxStrLen = 65536u;
// OBM3 v1 without this bit keeps its original layout. Battle saves append a versioned continuation.
constexpr u32 kBattleContinuation = 1u << 2u;
constexpr u32 kBattleContinuationVersion = 1u;
constexpr u32 kCameraPan = 1u << 3u;
constexpr u32 kFieldRoutes = 1u << 4u;

class PodWriter {
public:
    explicit PodWriter(std::vector<::core::byte>& buf) noexcept : m_out(buf) {}

    void AppendRaw(const void* src, usize n) {
        if (n == 0u) return;
        const usize at = m_out.size();
        m_out.resize(at + n);
        std::memcpy(m_out.data() + at, src, n);
    }

    template <typename T> void Val(const T& v) {
        if constexpr (std::is_same_v<T, bool>) {
            ::core::AppendLe<u8>(m_out, v ? 1u : 0u);
        } else if constexpr (std::is_same_v<T, f32>) {
            ::core::AppendLe<u32>(m_out, std::bit_cast<u32>(v));
        } else if constexpr (std::is_same_v<T, f64>) {
            ::core::AppendLe<u64>(m_out, std::bit_cast<u64>(v));
        } else if constexpr (std::is_same_v<T, Str> || std::is_same_v<T, StrView>) {
            ::core::AppendLe<u32>(m_out, static_cast<u32>(v.size()));
            AppendRaw(v.data(), v.size());
        } else if constexpr (std::is_same_v<T, std::vector<u32>>) {
            ::core::AppendLe<u32>(m_out, static_cast<u32>(v.size()));
            for (u32 elem : v) ::core::AppendLe<u32>(m_out, elem);
        } else if constexpr (std::is_same_v<T, std::vector<u8>>) {
            ::core::AppendLe<u32>(m_out, static_cast<u32>(v.size()));
            AppendRaw(v.data(), v.size());
        } else if constexpr (std::is_enum_v<T>) {
            Val(static_cast<std::underlying_type_t<T>>(v));
        } else {
            ::core::AppendLe<std::make_unsigned_t<T>>(m_out, static_cast<std::make_unsigned_t<T>>(v));
        }
    }

    template <typename... T> void Fields(const T&... fields) { (Val(fields), ...); }

    template <usize N> void Bytes(const std::array<u8, N>& arr) { AppendRaw(arr.data(), N); }

private:
    std::vector<::core::byte>& m_out;
};

struct RecordLimits {
    usize minimum = 0u;
    usize maximum = kMaxVecCount;
    usize minimum_bytes = 1u;
};

class PodReader {
public:
    explicit PodReader(::core::ByteSpan data) noexcept : m_r(data) {}

    [[nodiscard]] bool Ok() const noexcept { return m_ok; }
    [[nodiscard]] usize Remaining() const noexcept { return m_r.Remaining(); }

    // Each field consumes its own wire representation. Stop before touching the next destination on failure.
    template <typename... T> bool Fields(T&... dst) { return (Val(dst) && ...); }

    template <typename T, typename ReadRecord>
    bool Records(std::vector<T>& records, ReadRecord read, RecordLimits limits = {}) {
        u32 count = 0u;
        if (!Val(count) || count < limits.minimum || count > limits.maximum ||
            count > Remaining() / limits.minimum_bytes)
            return false;
        records.resize(count);
        // The reader advances through the wire format in record order.
        for (usize i = 0; i < records.size(); ++i) {
            if (!read(*this, records[i])) return false;
        }
        return true;
    }

    template <typename T> bool Val(T& dst) {
        if (!m_ok) return false;
        if constexpr (std::is_same_v<T, bool>) {
            const auto v = m_r.Le<u8>();
            if (!v || *v > 1u) return Fail();
            dst = (*v != 0u);
        } else if constexpr (std::is_same_v<T, f32>) {
            const auto v = m_r.Le<u32>();
            if (!v) return Fail();
            dst = std::bit_cast<f32>(*v);
        } else if constexpr (std::is_same_v<T, f64>) {
            const auto v = m_r.Le<u64>();
            if (!v) return Fail();
            dst = std::bit_cast<f64>(*v);
        } else {
            using U = std::make_unsigned_t<T>;
            const auto v = m_r.Le<U>();
            if (!v) return Fail();
            dst = static_cast<T>(*v);
        }
        return true;
    }

    bool Val(Str& dst) { return ReadBlock(dst, kMaxStrLen); }
    bool Val(std::vector<u8>& dst) { return ReadBlock(dst, kMaxVecCount); }

    bool Val(std::vector<u32>& dst) {
        return Records(dst, [](PodReader& reader, u32& word) { return reader.Val(word); }) || Fail();
    }

    template <typename T, usize N> bool Val(std::array<T, N>& dst) {
        if constexpr (std::is_same_v<T, u8>) {
            return Bytes(dst);
        } else {
            for (auto& field : dst) {
                if (!Val(field)) return false;
            }
            return true;
        }
    }

    template <typename E> bool Enum(E& dst, E max_valid) noexcept {
        std::underlying_type_t<E> raw{};
        if (!Val(raw) || raw > static_cast<std::underlying_type_t<E>>(max_valid)) return Fail();
        dst = static_cast<E>(raw);
        return true;
    }

    // Fixed byte blocks are atomic even when the input ends partway through the block.
    template <usize N> bool Bytes(std::array<u8, N>& dst) noexcept {
        if (!m_ok) return false;
        const auto sp = m_r.Take(N);
        if (!sp) return Fail();
        std::memcpy(dst.data(), sp->data(), N);
        return true;
    }

private:
    template <typename T> bool ReadBlock(T& dst, usize limit) {
        u32 count = 0u;
        if (!Val(count) || count > limit) return Fail();
        const auto bytes = m_r.Take(count);
        if (!bytes) return Fail();
        if constexpr (std::is_same_v<T, Str>) {
            dst.assign(reinterpret_cast<const char*>(bytes->data()), bytes->size());
        } else {
            dst.resize(count);
            if (count > 0u) std::memcpy(dst.data(), bytes->data(), count);
        }
        return true;
    }
    bool Fail() noexcept {
        m_ok = false;
        return false;
    }

    ::core::ByteReader m_r;
    bool m_ok = true;
};

// OBM3 v1 stores these options in low-to-high bit order.
constexpr std::array kPolicyBits{
    &EnhancementPolicy::widescreen,
    &EnhancementPolicy::hd_lighting,
    &EnhancementPolicy::sprite_composition,
    &EnhancementPolicy::mod_hooks,
    &EnhancementPolicy::i18n,
    &EnhancementPolicy::rmlui_overlay,
    &EnhancementPolicy::extended_limits,
    &EnhancementPolicy::cascaded_shadows,
    &EnhancementPolicy::contact_ao_capsules,
    &EnhancementPolicy::suppress_painted_ovals,
    &EnhancementPolicy::pbr_materials,
    &EnhancementPolicy::subtick_interpolation,
    &EnhancementPolicy::low_gpu_fishing_fallback,
};

void WritePolicy(PodWriter& w, const EnhancementPolicy& p) {
    u32 flags = 0u;
    for (usize i = 0u; i < kPolicyBits.size(); ++i) {
        if (p.*kPolicyBits[i]) flags |= 1u << i;
    }
    w.Val(flags);
    w.Val(p.shadow_map_resolution);
    w.Val(p.shadow_cascade_count);
    w.Val(p.shadow_pcf_radius);
    w.Val(p.shadow_normal_offset_bias);
    w.Val(p.shadow_slope_depth_bias);
    w.Val(p.target_refresh_hz);
}

bool ReadPolicy(PodReader& r, EnhancementPolicy& p) noexcept {
    u32 flags = 0u;
    if (!r.Fields(flags, p.shadow_map_resolution, p.shadow_cascade_count, p.shadow_pcf_radius,
                  p.shadow_normal_offset_bias, p.shadow_slope_depth_bias, p.target_refresh_hz)) {
        return false;
    }
    for (usize i = 0u; i < kPolicyBits.size(); ++i) p.*kPolicyBits[i] = (flags & (1u << i)) != 0u;
    return true;
}

void WriteWorldFlags(PodWriter& w, const sim_world::WorldFlagStore& f) {
    for (const auto& row : f.scenario_flags) w.Bytes(row);
    w.Bytes(f.event_flags);
    w.Bytes(f.chest_flags);
    w.Bytes(f.search_spot_flags);
    w.Bytes(f.script_vars);
    w.Val(f.active_scenario);
}

bool ReadWorldFlags(PodReader& r, sim_world::WorldFlagStore& f) noexcept {
    for (auto& row : f.scenario_flags) {
        if (!r.Bytes(row)) return false;
    }
    return r.Bytes(f.event_flags) && r.Bytes(f.chest_flags) && r.Bytes(f.search_spot_flags) && r.Bytes(f.script_vars) &&
           r.Val(f.active_scenario);
}

void WriteCharStats(PodWriter& w, const sim_party::CharacterStatsBlock& s) {
    const std::array<i64, 7u> nums{{s.max_hp, s.max_ap, s.power, s.defense, s.agility, s.intelligence, s.extra_stat}};
    for (i64 v : nums) w.Val(v);
    w.Val(s.willpower);
    w.Bytes(s.resistances);
    w.Val(s.surprise_chance);
    w.Val(s.reprisal_chance);
    w.Val(s.critical_chance);
    w.Val(s.evasion);
    w.Val(s.accuracy);
}

bool ReadCharStats(PodReader& r, sim_party::CharacterStatsBlock& s) noexcept {
    return r.Val(s.max_hp) && r.Val(s.max_ap) && r.Val(s.power) && r.Val(s.defense) && r.Val(s.agility) &&
           r.Val(s.intelligence) && r.Val(s.extra_stat) && r.Val(s.willpower) && r.Bytes(s.resistances) &&
           r.Val(s.surprise_chance) && r.Val(s.reprisal_chance) && r.Val(s.critical_chance) && r.Val(s.evasion) &&
           r.Val(s.accuracy);
}

void WritePartyState(PodWriter& w, const sim_party::PartySimulationState& p) {
    w.Val(static_cast<u32>(p.roster.size()));
    for (const auto& c : p.roster) {
        w.Val(c.record_slot);
        w.Val(c.character_id);
        w.Val(c.name);
        w.Val(c.level);
        w.Val(c.exp);
        w.Val(c.status);
        w.Val(c.party_flags);
        w.Val(c.hp);
        w.Val(c.ap);
        w.Val(c.willpower);
        w.Val(c.inoculations);
        w.Val(c.fatigue);
        w.Val(c.master_id);
        w.Val(c.master_enroll_level);
        const std::array<i64, 6u> mm{{c.master_mods.hp, c.master_mods.ap, c.master_mods.power, c.master_mods.defense,
                                      c.master_mods.agility, c.master_mods.intelligence}};
        for (i64 v : mm) w.Val(v);
        w.Val(c.equip.weapon);
        w.Val(c.equip.shield);
        w.Val(c.equip.helmet);
        w.Val(c.equip.armor);
        w.Val(c.equip.accessories);
        WriteCharStats(w, c.base_stats);
        WriteCharStats(w, c.derived_stats);
        w.Val(c.abilities.healing);
        w.Val(c.abilities.assist);
        w.Val(c.abilities.attack);
        w.Val(c.abilities.skill);
    }
    w.Val(p.field_order);
    w.Val(p.battle_order);
    w.Val(p.formation);
    w.Val(p.party_menu_flags);
    w.Val(p.zenny);
    w.Val(p.total_zenny_earned);
    for (const auto& cat : p.inventory.categories) {
        w.Val(static_cast<u32>(cat.size()));
        for (const auto& st : cat) {
            w.Val(st.item_id);
            w.Val(st.count);
        }
    }
    w.Val(p.inventory.vital_items);
    w.Val(p.inventory.ability_stock);
    w.Val(p.unlocked_genes_mask);
    w.Val(p.extra_unlocked_genes);
    w.Bytes(p.recorded_gene_combos);
    w.Bytes(p.masters_met);
    w.Bytes(p.masters_apprenticed);
    w.Val(p.master_battle_streak);
    for (u32 word : p.learned_abilities_bits) w.Val(word);
    w.Val(p.extra_learned_abilities);
    w.Bytes(p.scene_event_flags);
    w.Bytes(p.char_stat_bonuses);
    w.Val(p.area_id);
    w.Val(p.entry_x_fixed);
    w.Val(p.entry_y_fixed);
    w.Val(p.entry_facing);
    w.Val(p.window_style);
    w.Val(p.window_clut);
    w.Val(p.emi_loaded_character_index);
    w.Val(p.game_flags);
    w.Val(p.play_hours);
    w.Val(p.play_minutes);
    w.Val(p.play_seconds);
    w.Val(p.play_frames);
    w.Val(p.battle_count);
    w.Val(p.chests_opened);
    w.Val(p.search_spots_found);
    w.Val(p.fishing_sessions);
    w.Bytes(p.script_vars);
}

bool ReadCharacter(PodReader& r, sim_party::CharacterRecord& c) {
    return r.Fields(c.record_slot, c.character_id, c.name, c.level, c.exp, c.status, c.party_flags) &&
           r.Fields(c.hp, c.ap, c.willpower, c.inoculations, c.fatigue, c.master_id, c.master_enroll_level) &&
           r.Fields(c.master_mods.hp, c.master_mods.ap, c.master_mods.power, c.master_mods.defense,
                    c.master_mods.agility, c.master_mods.intelligence) &&
           r.Fields(c.equip.weapon, c.equip.shield, c.equip.helmet, c.equip.armor, c.equip.accessories) &&
           ReadCharStats(r, c.base_stats) && ReadCharStats(r, c.derived_stats) &&
           r.Fields(c.abilities.healing, c.abilities.assist, c.abilities.attack, c.abilities.skill);
}

bool ReadPartyState(PodReader& r, sim_party::PartySimulationState& p) {
    if (!r.Records(p.roster, ReadCharacter) ||
        !r.Fields(p.field_order, p.battle_order, p.formation, p.party_menu_flags, p.zenny, p.total_zenny_earned)) {
        return false;
    }
    for (auto& category : p.inventory.categories) {
        if (!r.Records(category,
                       [](PodReader& reader, auto& stack) { return reader.Fields(stack.item_id, stack.count); }))
            return false;
    }
    return r.Fields(p.inventory.vital_items, p.inventory.ability_stock, p.unlocked_genes_mask,
                    p.extra_unlocked_genes) &&
           r.Fields(p.recorded_gene_combos, p.masters_met, p.masters_apprenticed, p.master_battle_streak) &&
           r.Fields(p.learned_abilities_bits, p.extra_learned_abilities, p.scene_event_flags, p.char_stat_bonuses) &&
           r.Fields(p.area_id, p.entry_x_fixed, p.entry_y_fixed, p.entry_facing) &&
           r.Fields(p.window_style, p.window_clut, p.emi_loaded_character_index, p.game_flags) &&
           r.Fields(p.play_hours, p.play_minutes, p.play_seconds, p.play_frames) &&
           r.Fields(p.battle_count, p.chests_opened, p.search_spots_found, p.fishing_sessions, p.script_vars);
}

void WriteWorldState(PodWriter& w, const sim_world::WorldNavState& ws) {
    w.Val(ws.current_area_id);
    w.Val(ws.x_fixed);
    w.Val(ws.y_fixed);
    w.Val(ws.facing);
    w.Val(ws.compass_heading);
    w.Val(ws.travel_mode);
    w.Val(ws.boat_unlocked);
    w.Val(ws.has_sea_charts);
    w.Val(ws.active_boat_route_id);
    w.Val(ws.voyage_steps_remaining);
    w.Val(ws.encounter_steps);
    w.Val(ws.encounter_threshold);
    w.Val(ws.encounters_disabled);
    w.Val(ws.world_banner_state);
    w.Val(ws.return_point.x_fixed);
    w.Val(ws.return_point.y_fixed);
    w.Val(ws.return_point.area_id);
    w.Val(ws.return_point.facing);
    w.Val(ws.return_point.pending);
    w.Val(ws.desert.clock);
    w.Val(ws.desert.days);
    w.Val(ws.desert.water_reserve);
    w.Val(ws.desert.drain_counter);
    w.Val(ws.desert.fatigue_hits);
    w.Val(ws.desert.hp_drain_ticks);
    w.Val(ws.desert.is_night);
    w.Val(ws.desert.manmo_triggered);
    WriteWorldFlags(w, ws.flags);
}

bool ReadWorldState(PodReader& r, sim_world::WorldNavState& ws) noexcept {
    auto& point = ws.return_point;
    auto& desert = ws.desert;
    return r.Fields(ws.current_area_id, ws.x_fixed, ws.y_fixed, ws.facing, ws.compass_heading) &&
           r.Enum(ws.travel_mode, sim_world::TravelMode::DesertCrossing) &&
           r.Fields(ws.boat_unlocked, ws.has_sea_charts, ws.active_boat_route_id, ws.voyage_steps_remaining) &&
           r.Fields(ws.encounter_steps, ws.encounter_threshold, ws.encounters_disabled, ws.world_banner_state) &&
           r.Fields(point.x_fixed, point.y_fixed, point.area_id, point.facing, point.pending) &&
           r.Fields(desert.clock, desert.days, desert.water_reserve, desert.drain_counter, desert.fatigue_hits,
                    desert.hp_drain_ticks, desert.is_night, desert.manmo_triggered) &&
           ReadWorldFlags(r, ws.flags);
}

void WriteBattlerStats(PodWriter& w, const sim_rules::BattlerBaseStats& s) {
    const std::array<i64, 8u> fields{
        {s.power, s.defense, s.agility, s.intelligence, s.accuracy, s.evasion, s.critical_chance, s.reprisal_chance}};
    for (i64 v : fields) w.Val(v);
    w.Bytes(s.resistances);
}

bool ReadBattlerStats(PodReader& r, sim_rules::BattlerBaseStats& s) noexcept {
    const std::array<i64*, 8u> fields{{&s.power, &s.defense, &s.agility, &s.intelligence, &s.accuracy, &s.evasion,
                                       &s.critical_chance, &s.reprisal_chance}};
    for (i64* dst : fields) {
        if (!r.Val(*dst)) return false;
    }
    return r.Bytes(s.resistances);
}

void WriteBattleState(PodWriter& w, const sim_battle::BattleState& b) {
    w.Val(b.encounter_id);
    w.Val(b.area_id);
    w.Val(b.scripted);
    w.Val(b.surprise);
    w.Val(b.formation);
    w.Val(b.formation_applied);
    w.Val(b.has_midas_stone);
    w.Val(b.phase);
    w.Val(b.outcome);
    w.Val(b.round);
    w.Val(b.escape_attempts);
    w.Val(b.action_lock);
    w.Val(b.enemy_event_selector);
    w.Val(b.ex_turn_mode);
    w.Val(b.influence_active);
    w.Val(b.influence_battler_slot);
    w.Val(b.influence_target_slot);
    w.Val(b.initial_enemy_count);
    w.Val(b.living_party_count);
    w.Val(b.living_enemy_count);
    w.Val(b.reward_exp);
    w.Val(b.reward_zenny);
    w.Val(b.rng.state);
    w.Val(static_cast<u32>(b.turn_cursor));
    w.Val(b.turn_order);
    w.Val(b.learned_ability_bits);

    w.Val(static_cast<u32>(b.drops.size()));
    for (const auto& d : b.drops) {
        w.Val(d.item_id);
        w.Val(d.category);
        w.Val(d.count);
    }
    w.Val(static_cast<u32>(b.combatants.size()));
    for (const auto& c : b.combatants) {
        w.Val(c.slot);
        w.Val(c.side);
        w.Val(c.prototype_id);
        w.Val(c.name);
        w.Val(c.character_id);
        w.Val(c.enemy_family);
        w.Val(c.boss_special_id);
        w.Val(c.is_boss);
        w.Val(c.active);
        w.Val(c.escaped);
        w.Val(c.identified);
        w.Val(c.level);
        w.Val(c.hp);
        w.Val(c.max_hp);
        w.Val(c.ap);
        w.Val(c.max_ap);
        w.Val(c.fatigue);
        w.Val(c.willpower);
        WriteBattlerStats(w, c.base);
        WriteBattlerStats(w, c.stats);
        for (::core::i8 sm : c.stat_multipliers) w.Val(sm);
        w.Val(c.status);
        w.Val(c.weapon_elements);
        w.Val(c.defending);
        w.Val(c.examining);
        w.Val(c.examine_target_slot);
        w.Val(c.choice_ai);
        w.Val(c.event_flags);
        w.Val(c.reward_exp);
        w.Val(c.reward_zenny);
        for (u32 sk : c.ai_skills) w.Val(sk);
        w.Val(c.known_abilities);
        w.Val(c.learned_skills);
        w.Val(c.dragon.active);
        w.Val(c.dragon.form_id);
        w.Val(c.dragon.palette_id);
        w.Val(c.dragon.initial_ap_cost);
        w.Val(c.dragon.per_round_ap_upkeep);
        w.Val(c.dragon.saved_max_hp);
        w.Val(c.dragon.saved_max_ap);
        WriteBattlerStats(w, c.dragon.saved_base);
        w.Val(c.dragon.saved_abilities);
    }
}

bool ReadCombatant(PodReader& r, sim_battle::Combatant& c) {
    auto& dragon = c.dragon;
    return r.Val(c.slot) && r.Enum(c.side, sim_battle::CombatantSide::Enemy) &&
           r.Fields(c.prototype_id, c.name, c.character_id, c.enemy_family, c.boss_special_id) &&
           r.Fields(c.is_boss, c.active, c.escaped, c.identified, c.level, c.hp, c.max_hp, c.ap, c.max_ap, c.fatigue,
                    c.willpower) &&
           ReadBattlerStats(r, c.base) && ReadBattlerStats(r, c.stats) &&
           r.Fields(c.stat_multipliers, c.status, c.weapon_elements, c.defending, c.examining, c.examine_target_slot) &&
           r.Fields(c.choice_ai, c.event_flags, c.reward_exp, c.reward_zenny, c.ai_skills, c.known_abilities,
                    c.learned_skills) &&
           r.Fields(dragon.active, dragon.form_id, dragon.palette_id, dragon.initial_ap_cost,
                    dragon.per_round_ap_upkeep, dragon.saved_max_hp, dragon.saved_max_ap) &&
           ReadBattlerStats(r, dragon.saved_base) && r.Val(dragon.saved_abilities);
}

bool ReadBattleState(PodReader& r, sim_battle::BattleState& b) {
    u32 cursor = 0u;
    if (!r.Fields(b.encounter_id, b.area_id, b.scripted, b.surprise) ||
        !r.Enum(b.formation, sim_battle::PartyFormation::Refuge) || !r.Fields(b.formation_applied, b.has_midas_stone) ||
        !r.Enum(b.phase, sim_battle::BattlePhase::Finished) || !r.Enum(b.outcome, sim_battle::BattleOutcome::Escaped) ||
        !r.Fields(b.round, b.escape_attempts, b.action_lock, b.enemy_event_selector) ||
        !r.Enum(b.ex_turn_mode, sim_battle::ExTurnMode::Both) ||
        !r.Fields(b.influence_active, b.influence_battler_slot, b.influence_target_slot) ||
        !r.Fields(b.initial_enemy_count, b.living_party_count, b.living_enemy_count, b.reward_exp, b.reward_zenny) ||
        !r.Fields(b.rng.state, cursor, b.turn_order, b.learned_ability_bits)) {
        return false;
    }
    b.turn_cursor = cursor;
    // Three stat blocks alone encode eight 64-bit stats each, even with no variable-length data.
    constexpr usize kCombatantStatBytes = 3u * 8u * sizeof(i64);
    return r.Records(b.drops, [](PodReader& reader, auto& drop) {
        return reader.Fields(drop.item_id, drop.category, drop.count);
    }) && r.Records(b.combatants, ReadCombatant, {.minimum_bytes = kCombatantStatBytes});
}

// Share the wire order for the mutable fields absent from the original OBM3 combatant.
decltype(auto) VisitCombatFlags(auto& c, auto visit) {
    return visit(c.weapon_demon_slayer, c.weapon_dragon_slayer, c.has_beast_spear, c.has_life_armor,
                 c.regen_accessory_count, c.immune, c.damage_halved, c.forced_reprisal, c.power_boost, c.meditation,
                 c.always_hits, c.charging, c.dragon_form_queued, c.dragon_form_new, c.berserk_kaiser,
                 c.controlled_kaiser, c.selection_bonus, c.zero_holy_resist, c.zero_fire_resist, c.suppression_exempt,
                 c.preemptive_turn, c.soul_gem_available, c.focus_counter, c.meditation_counter, c.charge_counter,
                 c.status_counter, c.recovery_counter, c.triggered_reactions_mask, c.boss_phase_tier);
}

bool WriteBattleContinuation(PodWriter& w, const sim_battle::BattleState& battle) {
    if (battle.combatants.size() > kMaxVecCount) return false;
    const auto write = [&w](const auto&... fields) { (w.Val(fields), ...); };
    w.Val(kBattleContinuationVersion);
    for (const auto& c : battle.combatants) {
        if (c.reactions.size() > kMaxVecCount) return false;
        VisitCombatFlags(c, write);
        for (const auto& drop : c.drops) write(drop.item_id, drop.category, drop.rate, drop.flags);
        w.Val(static_cast<u32>(c.reactions.size()));
        for (const auto& rx : c.reactions) {
            write(rx.condition, rx.effect_type, rx.selector, rx.value, rx.choice_ai, rx.message_id);
            for (const auto skill : rx.skills) w.Val(skill);
        }
    }
    return true;
}

bool ReadBattleContinuation(PodReader& r, sim_battle::BattleState& battle) {
    u32 version{};
    if (!r.Val(version) || version != kBattleContinuationVersion || battle.combatants.empty()) return false;
    const auto read = [&r](auto&... fields) { return r.Fields(fields...); };
    const auto read_reaction = [](PodReader& reader, sim_battle::EnemyReactionRule& rx) {
        return reader.Fields(rx.condition, rx.effect_type, rx.selector, rx.value, rx.choice_ai, rx.message_id,
                             rx.skills);
    };
    constexpr usize kReactionBytes = 5u + sizeof(i16) + sizeof(u32) * sim_battle::EnemyReactionRule{}.skills.size();
    for (auto& c : battle.combatants) {
        if (!VisitCombatFlags(c, read)) return false;
        for (auto& drop : c.drops) {
            if (!read(drop.item_id, drop.category, drop.rate, drop.flags)) return false;
        }
        if (!r.Records(c.reactions, read_reaction, {.minimum_bytes = kReactionBytes})) return false;
    }
    return true;
}

void WriteFishingState(PodWriter& w, const sim_minigames::FishingState& fs) {
    w.Val(fs.phase);
    w.Val(fs.rod_index);
    w.Val(fs.lure_index);
    w.Val(fs.lure_stock);
    w.Val(fs.frame_count);
    w.Val(fs.cast_gauge.pos);
    w.Val(fs.cast_gauge.step_delta);
    w.Val(fs.cast_gauge.quad_velocity);
    w.Val(fs.lure.pos_x);
    w.Val(fs.lure.pos_y);
    w.Val(fs.lure.target_y);
    w.Val(fs.gauge_center);
    w.Val(fs.gauge_vel);
    w.Val(fs.gauge_auto_timer);
    w.Val(fs.reel_selection);
    w.Val(fs.reel_burst_timer);
    w.Val(fs.reel_mode);
    w.Val(fs.prev_reel_mode);
    w.Val(fs.hooked_fish_index);
    w.Val(static_cast<u32>(fs.pond_fish.size()));
    for (const auto& f : fs.pond_fish) {
        w.Val(f.active);
        w.Val(f.species_index);
        w.Val(f.fish_row);
        w.Val(f.heading);
        const std::array<i32, 6u> coords{{f.pos_x, f.pos_y, f.depth_z, f.vel_x, f.vel_y, f.pull_vel}};
        for (i32 v : coords) w.Val(v);
        w.Val(f.fight_depth);
        w.Val(f.reel_nudge);
        w.Val(f.tension_frames);
        w.Val(f.ai_timer);
        w.Val(f.fight_mode);
        w.Val(f.jump_frames);
        w.Val(f.stamina_delta);
        w.Val(f.stamina);
        w.Val(f.stamina_max);
        w.Val(f.length_cm);
    }
    for (u32 c : fs.best_catches) w.Val(c);
    for (u32 c : fs.caught_bag) w.Val(c);
    w.Val(fs.last_caught_species);
    w.Val(fs.last_caught_length);
    w.Val(fs.last_catch_points);
    w.Val(fs.last_catch_new_record);
    w.Val(fs.total_catches);
    w.Val(fs.sessions_completed);
    w.Val(fs.equipped_rod_name);
    w.Val(fs.equipped_lure_name);
}

bool ReadFishingState(PodReader& r, sim_minigames::FishingState& fs) {
    const auto read_fish = [](PodReader& reader, sim_minigames::FishingFishState& f) {
        return reader.Fields(f.active, f.species_index, f.fish_row, f.heading, f.pos_x, f.pos_y, f.depth_z) &&
               reader.Fields(f.vel_x, f.vel_y, f.pull_vel, f.fight_depth, f.reel_nudge, f.tension_frames) &&
               reader.Fields(f.ai_timer, f.fight_mode, f.jump_frames, f.stamina_delta, f.stamina, f.stamina_max,
                             f.length_cm);
    };
    return r.Enum(fs.phase, sim_minigames::FishingPhase::Escaped) &&
           r.Fields(fs.rod_index, fs.lure_index, fs.lure_stock, fs.frame_count) &&
           r.Fields(fs.cast_gauge.pos, fs.cast_gauge.step_delta, fs.cast_gauge.quad_velocity, fs.lure.pos_x,
                    fs.lure.pos_y, fs.lure.target_y) &&
           r.Fields(fs.gauge_center, fs.gauge_vel, fs.gauge_auto_timer, fs.reel_selection, fs.reel_burst_timer) &&
           r.Enum(fs.reel_mode, sim_minigames::FishingReelMode::Fast) &&
           r.Enum(fs.prev_reel_mode, sim_minigames::FishingReelMode::Fast) && r.Val(fs.hooked_fish_index) &&
           r.Records(fs.pond_fish, read_fish) && r.Fields(fs.best_catches, fs.caught_bag) &&
           r.Fields(fs.last_caught_species, fs.last_caught_length, fs.last_catch_points, fs.last_catch_new_record) &&
           r.Fields(fs.total_catches, fs.sessions_completed, fs.equipped_rod_name, fs.equipped_lure_name);
}

void WriteFairyVillageState(PodWriter& w, const sim_minigames::FairyVillageState& fv) {
    w.Val(fv.initialized);
    w.Val(fv.food_stock);
    w.Val(fv.culture);
    w.Val(fv.job_progress);
    w.Val(fv.clear_power);
    w.Val(fv.build_power);
    w.Val(fv.area_stage);
    w.Val(fv.last_battle_count);
    for (u32 t : fv.group_timers) w.Val(t);
    for (const auto& row : fv.fortune_messages) {
        for (u16 m : row) w.Val(m);
    }
    w.Val(static_cast<u32>(fv.fairies.size()));
    for (const auto& f : fv.fairies) {
        w.Val(f.active);
        w.Val(f.job_type);
        w.Val(f.record_state);
        w.Val(f.copy_slot_state);
        w.Val(f.progress_anchor);
        w.Val(f.archetype_index);
        w.Val(f.name);
        w.Bytes(f.stats);
    }
    w.Val(static_cast<u32>(fv.rooms.size()));
    for (const auto& rm : fv.rooms) {
        w.Val(rm.type);
        w.Val(rm.subtype);
        w.Val(rm.style);
        w.Val(rm.level);
        w.Val(rm.timer_anchor);
    }
    w.Val(fv.inn_rest_count);
    w.Val(fv.casino_games_played);
    w.Val(fv.casino_net_zenny);
}

bool ReadFairyVillageState(PodReader& r, sim_minigames::FairyVillageState& fv) {
    const auto read_job = [](PodReader& reader, sim_minigames::FairyJobRecord& f) {
        return reader.Fields(f.active, f.job_type, f.record_state, f.copy_slot_state, f.progress_anchor,
                             f.archetype_index, f.name, f.stats);
    };
    const auto read_room = [](PodReader& reader, sim_minigames::FairyRoomSlot& room) {
        return reader.Enum(room.type, sim_minigames::FairyRoomType::Copy) &&
               reader.Fields(room.subtype, room.style, room.level, room.timer_anchor);
    };
    return r.Fields(fv.initialized, fv.food_stock, fv.culture, fv.job_progress, fv.clear_power, fv.build_power,
                    fv.area_stage, fv.last_battle_count) &&
           r.Fields(fv.group_timers, fv.fortune_messages) && r.Records(fv.fairies, read_job) &&
           r.Records(fv.rooms, read_room) && r.Fields(fv.inn_rest_count, fv.casino_games_played, fv.casino_net_zenny);
}

void WriteFieldState(PodWriter& w, const sim_field::FieldEngine& field) {
    w.Val(field.CurrentAreaId());
    w.Val(field.GameFlags());
    const auto& map = field.Map();
    w.Val(map.Width());
    w.Val(map.Height());
    w.Val(map.ScrollSeat());
    const u32 tile_count = static_cast<u32>(map.Width()) * static_cast<u32>(map.Height());
    for (u32 idx = 0u; idx < tile_count; ++idx) {
        const auto* t = map.TileAt(static_cast<i32>(idx % map.Width()), static_cast<i32>(idx / map.Width()));
        const sim_field::FieldTile tile = t != nullptr ? *t : sim_field::FieldTile{};
        for (::core::i8 c : tile.corners) w.Val(c);
        w.Val(tile.code);
        w.Val(tile.grid);
        w.Val(tile.height_offset);
    }
    const auto& cam = field.Camera().State();
    w.Val(cam.angle.vx);
    w.Val(cam.angle.vy);
    w.Val(cam.angle.vz);
    w.Val(cam.scroll_x_fixed);
    w.Val(cam.scroll_y_fixed);
    w.Val(cam.height);
    w.Val(cam.offset_x);
    w.Val(cam.offset_y);
    w.Val(cam.offset_z);

    const auto& sc = field.Sequencer().State();
    w.Val(sc.scenario_id);
    w.Val(sc.flags);
    w.Val(sc.mode);
    w.Val(sc.staged_actor_slot);
    w.Val(sc.step);
    w.Val(sc.sub_step);
    w.Val(sc.timer);
    w.Val(sc.last_encounter_steps);

    w.Val(static_cast<u32>(field.PartyMembers().size()));
    for (const auto& pm : field.PartyMembers()) {
        w.Val(pm.slot);
        w.Val(pm.character_id);
        w.Val(pm.x_fixed);
        w.Val(pm.y_fixed);
        w.Val(pm.z_fixed);
        w.Val(pm.facing);
        w.Val(pm.speed_index);
        w.Val(pm.motion_mode);
        w.Val(pm.hidden);
        w.Val(pm.offscreen);
    }
    const auto actors = field.Actors().Values();
    w.Val(static_cast<u32>(actors.size()));
    for (const auto& a : actors) {
        w.Val(a.slot_index);
        w.Val(a.scene_record_id);
        w.Val(a.flags);
        w.Val(a.direction);
        w.Val(a.x_fixed);
        w.Val(a.y_fixed);
        w.Val(a.z_fixed);
        w.Val(a.mirror);
        w.Val(a.half_width);
        w.Val(a.half_height);
        w.Val(a.is_party_actor);
        w.Val(a.character_id);
    }
}

// Appending the in-flight walk preserves the original field records in older OBM3 snapshots.
void WriteFieldMotion(PodWriter& w, const sim_field::FieldEngine& field, u32 walk_ticks) {
    w.Val(walk_ticks);
    const auto& cam = field.Camera().State();
    w.Val(cam.cam_x);
    w.Val(cam.cam_y);
    w.Val(cam.speed);
    w.Val(cam.height_delta);
    w.Val(cam.moving);
    for (const auto& pm : field.PartyMembers()) {
        w.Val(pm.vel_x);
        w.Val(pm.vel_y);
        w.Val(pm.vel_z);
        w.Val(pm.timer);
        w.Val(pm.wide_footprint);
        w.Val(pm.height_offset_enabled);
        w.Val(pm.poison_counter);
        w.Val(pm.confusion_countdown);
    }
    for (const auto& actor : field.Actors().Values()) {
        w.Val(actor.anim_script_id);
        w.Val(actor.anim_pc);
        w.Val(actor.interaction_flags);
        w.Val(actor.option_flags);
        w.Val(actor.record_type);
        w.Val(actor.timer);
        w.Val(actor.scale_flag);
        w.Val(actor.scale_x);
        w.Val(actor.scale_y);
    }
}

struct StagedFieldData {
    u32 walk_ticks = 0u;
    u16 area_id = 0u;
    u16 game_flags = 0u;
    sim_field::FieldMapGrid map{};
    sim_field::FieldCameraState cam{};
    sim_field::ScenarioProgressState scenario{};
    std::vector<sim_field::FieldPartyMember> party_members{};
    std::vector<sim_field::FieldActorRecord> actors{};
};

bool ReadFieldMotion(PodReader& r, StagedFieldData& field) {
    auto& cam = field.cam;
    if (!r.Fields(field.walk_ticks, cam.cam_x, cam.cam_y, cam.speed, cam.height_delta, cam.moving)) return false;
    for (auto& pm : field.party_members) {
        if (!r.Fields(pm.vel_x, pm.vel_y, pm.vel_z, pm.timer, pm.wide_footprint, pm.height_offset_enabled,
                      pm.poison_counter, pm.confusion_countdown))
            return false;
    }
    for (auto& actor : field.actors) {
        if (!r.Fields(actor.anim_script_id, actor.anim_pc, actor.interaction_flags, actor.option_flags,
                      actor.record_type, actor.timer, actor.scale_flag, actor.scale_x, actor.scale_y))
            return false;
    }
    return true;
}

// Pan origins accumulate in signed 16.16. Zoom instead rounds and clamps after each camera step.
bool CanResumePan(const sim_field::FieldCameraState& cam) noexcept {
    const auto& p = cam.pan;
    const auto fits = [&](i64 origin, i64 step) { return std::in_range<i32>(origin + step * p.remaining_frames); };
    if (!fits(p.origin_x_fixed, p.step_x_fixed) || !fits(p.origin_y_fixed, p.step_y_fixed) ||
        !fits(p.origin_z_fixed, p.step_z_fixed))
        return false;
    if (!p.with_zoom) return true;
    i64 zoom = cam.offset_z;
    for (u32 i = 0u; i < p.remaining_frames; ++i) {
        const auto next = zoom * sim_field::kCoordOne + p.zoom_vel_fixed;
        if (!std::in_range<i32>(next)) return false;
        zoom = static_cast<i16>(static_cast<u32>(next) >> static_cast<u32>(sim_field::kCoordShift));
        if (p.zoom_vel_fixed < 0)
            zoom = std::max<i64>(zoom, p.target_offset_z);
        else
            zoom = std::min<i64>(zoom, p.target_offset_z);
    }
    return true;
}

bool TransferCameraPan(auto& archive, auto& cam) {
    auto& p = cam.pan;
    const auto fields = [&] {
        return archive.Fields(p.with_zoom, p.remaining_frames, p.origin_x_fixed, p.origin_y_fixed, p.origin_z_fixed,
                              p.step_x_fixed, p.step_y_fixed, p.step_z_fixed, p.target_angle.vx, p.target_angle.vy,
                              p.target_angle.vz, p.target_offset_z, p.zoom_vel_fixed);
    };
    if constexpr (std::is_same_v<decltype(archive), PodWriter&>) {
        if (!CanResumePan(cam)) return false;
        fields();
        return true;
    } else {
        // The final target snap occurs one step after the counter reaches zero.
        p.active = true;
        return fields() && CanResumePan(cam);
    }
}

// A route references the mounted setup row. No overlay bytes are embedded in a save.
bool ValidRoute(const sim_field::FieldActorRecord& a, const sim_field::FieldMapGrid& map) {
    constexpr u8 kRouteMode = 4u;
    constexpr u8 kLongestLeg = 32u;
    constexpr i32 kHeightRange = std::numeric_limits<u16>::max();
    if (a.is_party_actor || a.mode != kRouteMode || a.direction >= 2u * sim_field::kFacingCount ||
        a.move_mode >= sim_field::kRouteSpeedScaleCount || !sim_field::kRouteSpeedScale[a.move_mode] ||
        a.script_steps >= sim_field::kFacingCount || a.timer > kLongestLeg || a.route->setup_index >= kMaxVecCount)
        return false;
    const auto inside = [](i64 start, i64 velocity, i64 frames, i32 cells) {
        const i64 end = start + velocity * frames;
        return std::min(start, end) >= 0 && std::max(start, end) < cells * sim_field::kCoordOne;
    };
    return inside(a.x_fixed, a.vel_x, a.timer, map.Width()) && inside(a.y_fixed, a.vel_y, a.timer, map.Height()) &&
           a.vel_z >= -kHeightRange && a.vel_z <= kHeightRange;
}

bool WriteRoutes(PodWriter& w, const sim_field::FieldEngine& field) {
    for (const auto& a : field.Actors().Values()) {
        w.Val(a.route.has_value());
        if (!a.route) continue;
        if (!ValidRoute(a, field.Map())) return false;
        w.Val(a.route->setup_index);
        w.Val(a.route->pose_ticks);
        w.Val(a.mode);
        w.Val(a.move_mode);
        w.Val(a.script_index);
        w.Val(a.script_cursor);
        w.Val(a.script_steps);
        w.Val(a.vel_x);
        w.Val(a.vel_y);
        w.Val(a.vel_z);
        w.Val(a.message_id);
        w.Val(a.target_direction);
        w.Val(a.voice_flags);
    }
    return true;
}

bool ReadRoutes(PodReader& r, StagedFieldData& field) {
    bool found = false;
    for (auto& a : field.actors) {
        bool active = false;
        if (!r.Val(active)) return false;
        if (!active) continue;
        found = true;
        auto& route = a.route.emplace();
        if (!r.Fields(route.setup_index, route.pose_ticks, a.mode, a.move_mode, a.script_index, a.script_cursor,
                      a.script_steps, a.vel_x, a.vel_y, a.vel_z, a.message_id, a.target_direction, a.voice_flags) ||
            !ValidRoute(a, field.map))
            return false;
    }
    return found;
}

bool ReadFieldMap(PodReader& r, sim_field::FieldMapGrid& map) {
    u8 width = 0u;
    u8 height = 0u;
    u16 scroll_seat = 0u;
    if (!r.Fields(width, height, scroll_seat)) return false;
    if (width == 0u || height == 0u) return true;
    map.Resize(width, height);
    map.SetScrollSeat(scroll_seat);
    const u32 total = static_cast<u32>(width) * static_cast<u32>(height);
    for (u32 idx = 0u; idx < total; ++idx) {
        auto* tile = map.TileAt(static_cast<i32>(idx % width), static_cast<i32>(idx / width));
        if (!tile || !r.Fields(tile->corners, tile->code, tile->grid, tile->height_offset)) return false;
    }
    return true;
}

bool ReadFieldState(PodReader& r, StagedFieldData& out) {
    const auto read_member = [](PodReader& reader, sim_field::FieldPartyMember& pm) {
        return reader.Fields(pm.slot, pm.character_id, pm.x_fixed, pm.y_fixed, pm.z_fixed, pm.facing, pm.speed_index) &&
               reader.Enum(pm.motion_mode, sim_field::MemberMotionMode::Falling) &&
               reader.Fields(pm.hidden, pm.offscreen);
    };
    const auto read_actor = [](PodReader& reader, sim_field::FieldActorRecord& a) {
        return reader.Fields(a.slot_index, a.scene_record_id, a.flags, a.direction, a.x_fixed, a.y_fixed, a.z_fixed) &&
               reader.Fields(a.mirror, a.half_width, a.half_height, a.is_party_actor, a.character_id);
    };
    auto& cam = out.cam;
    auto& sc = out.scenario;
    return r.Fields(out.area_id, out.game_flags) && ReadFieldMap(r, out.map) &&
           r.Fields(cam.angle.vx, cam.angle.vy, cam.angle.vz, cam.scroll_x_fixed, cam.scroll_y_fixed, cam.height,
                    cam.offset_x, cam.offset_y, cam.offset_z) &&
           r.Fields(sc.scenario_id, sc.flags, sc.mode, sc.staged_actor_slot, sc.step, sc.sub_step, sc.timer,
                    sc.last_encounter_steps) &&
           r.Records(out.party_members, read_member) && r.Records(out.actors, read_actor);
}

struct StagedDialogueData {
    sim_world::DialogueStepMode mode = sim_world::DialogueStepMode::Idle;
    Str dialogue_id{};
    Str i18n_key{};
    Str resolved_text{};
    std::vector<Str> choices{};
    u32 current_page = 0u;
    u32 revealed_clusters = 0u;
    i32 selected_choice = -1;
};

void WriteDialogueState(PodWriter& w, const sim_world::DialogueStepState& ds) {
    w.Val(ds.mode);
    w.Val(ds.dialogue_id);
    w.Val(ds.i18n_key);
    w.Val(ds.resolved_text);
    w.Val(static_cast<u32>(ds.choices.size()));
    for (const auto& ch : ds.choices) w.Val(ch);
    w.Val(static_cast<u32>(ds.current_page));
    w.Val(static_cast<u32>(ds.revealed_clusters));
    w.Val(ds.selected_choice);
}

bool ReadDialogueState(PodReader& r, StagedDialogueData& ds) {
    return r.Enum(ds.mode, sim_world::DialogueStepMode::Finished) &&
           r.Fields(ds.dialogue_id, ds.i18n_key, ds.resolved_text) &&
           r.Records(ds.choices, [](PodReader& reader, Str& choice) { return reader.Val(choice); }) &&
           r.Fields(ds.current_page, ds.revealed_clusters, ds.selected_choice);
}

void RestoreDialogueStepper(sim_world::DialogueStepper& dst, const StagedDialogueData& src) {
    if (src.mode == sim_world::DialogueStepMode::Idle) {
        dst.Reset();
        return;
    }
    const bool prev_bypass = dst.IsVanillaBypass();
    dst.SetVanillaBypass(true);
    (void)dst.StartRaw(src.dialogue_id, src.i18n_key, src.resolved_text, src.choices);
    dst.SetVanillaBypass(prev_bypass);

    for (u32 p = 0u; p < src.current_page && dst.State().current_page < src.current_page; ++p) {
        dst.Confirm();
        dst.Confirm();
    }
    while (dst.State().mode == sim_world::DialogueStepMode::Revealing &&
           dst.State().revealed_clusters < src.revealed_clusters) {
        dst.Tick(1u);
    }
    if (src.mode == sim_world::DialogueStepMode::WaitingChoice && src.selected_choice >= 0) {
        (void)dst.SelectChoice(static_cast<usize>(src.selected_choice));
    } else if (src.mode == sim_world::DialogueStepMode::Finished) {
        if (dst.State().mode == sim_world::DialogueStepMode::Revealing) dst.Confirm();
        if (dst.State().mode == sim_world::DialogueStepMode::WaitingChoice && src.selected_choice >= 0) {
            (void)dst.SelectChoice(static_cast<usize>(src.selected_choice));
        }
        if (dst.State().mode != sim_world::DialogueStepMode::Finished) dst.Confirm();
    }
}

void WritePhaseStack(PodWriter& w, Span<const sim_world::PhaseEntry> entries) {
    w.Val(static_cast<u32>(entries.size()));
    for (const auto& entry : entries) {
        w.Val(entry.phase);
        w.Val(entry.context_id);
        w.Val(entry.flags);
    }
}

void WritePhaseStates(PodWriter& w, const TitlePhaseState& t, const CampPhaseState& c, const ShopPhaseState& s,
                      const BattlePhaseState& b, const WorldMapPhaseState& wm, const FairyVillagePhaseState& f,
                      const CutscenePhaseState& cs, const EndingPhaseState& e) {
    w.Fields(t.menu_cursor, t.elapsed_ticks, t.new_game_started);
    w.Fields(c.menu_cursor, c.item, c.member, c.rest_count, c.elapsed_ticks);
    w.Fields(s.selected_stock_index, s.sell_mode, s.quantity, s.transactions_completed, s.last_zenny_delta,
             s.elapsed_ticks);
    w.Fields(b.command_cursor, b.option, b.target, static_cast<u32>(b.orders.size()));
    for (const auto& a : b.orders)
        w.Fields(a.actor_slot, a.command, a.target.scope, a.target.slot, a.ability_id, a.item_id, a.item_category,
                 a.dragon_genes, a.force_critical);
    w.Fields(b.rounds_stepped, b.elapsed_ticks, b.pending_finish_ticks);
    w.Fields(wm.steps_taken, wm.elapsed_ticks, wm.field_counter, wm.last_encounter_triggered, wm.last_boat_arrived);
    w.Fields(f.selected_fairy_slot, f.selected_room_index, f.elapsed_ticks, f.village_ticks_run);
    w.Fields(cs.elapsed_ticks, cs.steps_executed, cs.completed);
    w.Fields(e.credits_tick, e.total_credits_ticks, e.scroll_progress, e.credits_complete);
}

void WriteProps(PodWriter& w, Span<const ChrysmCrystalProp> chrysm, Span<const DragonGeneProp> genes) {
    w.Val(static_cast<u32>(chrysm.size()));
    for (const auto& p : chrysm) {
        w.Val(p.entity_id);
        w.Val(p.position.x);
        w.Val(p.position.y);
        w.Val(p.position.z);
        w.Val(p.half_extents.x);
        w.Val(p.half_extents.y);
        w.Val(p.half_extents.z);
        w.Val(p.broken_shard);
        w.Val(p.albedo_tex_id);
        w.Val(p.normal_tex_id);
    }
    w.Val(static_cast<u32>(genes.size()));
    for (const auto& p : genes) {
        w.Val(p.entity_id);
        w.Val(p.gene_id);
        w.Val(p.position.x);
        w.Val(p.position.y);
        w.Val(p.position.z);
        w.Val(p.radius);
        w.Val(p.reactivity);
        w.Val(p.albedo_tex_id);
        w.Val(p.normal_tex_id);
    }
}

bool ReadProps(PodReader& r, std::vector<ChrysmCrystalProp>& chrysm, std::vector<DragonGeneProp>& genes) {
    const auto read_crystal = [](PodReader& reader, ChrysmCrystalProp& p) {
        return reader.Fields(p.entity_id, p.position.x, p.position.y, p.position.z) &&
               reader.Fields(p.half_extents.x, p.half_extents.y, p.half_extents.z, p.broken_shard, p.albedo_tex_id,
                             p.normal_tex_id);
    };
    const auto read_gene = [](PodReader& reader, DragonGeneProp& p) {
        return reader.Fields(p.entity_id, p.gene_id, p.position.x, p.position.y, p.position.z) &&
               reader.Fields(p.radius, p.reactivity, p.albedo_tex_id, p.normal_tex_id);
    };
    return r.Records(chrysm, read_crystal) && r.Records(genes, read_gene);
}

struct SessionPayload {
    ::core::ByteSpan bytes;
    u32 flags;
};

[[nodiscard]] Opt<SessionPayload> VerifiedPayload(::core::ByteSpan bytes) {
    if (bytes.size() < kHeaderBytes) return std::nullopt;
    const auto prefix = bytes.first(kPrefixBytes);
    const auto payload = bytes.subspan(kHeaderBytes);
    const u32 flags = ::core::LoadLe<u32>(prefix.data() + kFlagsOffset);
    if ((flags & ~(kModernStateFlagVanilla | kFlagFieldMotion | kBattleContinuation | kCameraPan | kFieldRoutes)) !=
            0u ||
        ::core::LoadLe<u32>(prefix.data()) != kModernStateMagic ||
        ::core::LoadLe<u32>(prefix.data() + kVersionOffset) != kModernStateVersion ||
        ::core::LoadLe<u32>(prefix.data() + kPayloadSizeOffset) != payload.size())
        return std::nullopt;
    ::core::SHA256Hasher hasher;
    hasher.Update(prefix);
    hasher.Update(payload);
    const auto digest = hasher.Finalize();
    const auto stored = bytes.subspan(kPrefixBytes, ::core::kSha256DigestSize);
    if (!::core::ConstantTimeEqual(stored, std::as_bytes(std::span{digest}))) return std::nullopt;
    return SessionPayload{payload, flags};
}

bool ReadOrders(PodReader& r, BattlePhaseState& battle) {
    const auto read = [](PodReader& reader, sim_battle::BattleAction& a) {
        return reader.Val(a.actor_slot) && reader.Enum(a.command, sim_battle::BattleCommandType::DragonRevert) &&
               reader.Enum(a.target.scope, sim_battle::TargetScope::BothSides) &&
               reader.Fields(a.target.slot, a.ability_id, a.item_id, a.item_category, a.dragon_genes, a.force_critical);
    };
    return r.Fields(battle.command_cursor, battle.option, battle.target) &&
           battle.command_cursor < kBattleCommands.size() && r.Records(battle.orders, read) &&
           r.Fields(battle.rounds_stepped, battle.elapsed_ticks, battle.pending_finish_ticks);
}

struct StagedSessionHeader {
    u64 tick_count = 0u;
    u64 cut_epoch = 1u;
    f64 accum_sec = 0.0;
    u32 active_shop_id = 0u;
    f32 time_of_day = kInitialTimeOfDay;
    bool interior = false;
    u32 rng_state = 1u;
    EnhancementPolicy policy{};
    std::vector<sim_world::PhaseEntry> phases;
    TitlePhaseState title{};
    CampPhaseState camp{};
    ShopPhaseState shop{};
    BattlePhaseState battle{};
    WorldMapPhaseState world_map{};
    FairyVillagePhaseState village{};
    CutscenePhaseState cutscene{};
    EndingPhaseState ending{};

    bool Read(PodReader& r) {
        const auto read_phase = [](PodReader& reader, sim_world::PhaseEntry& entry) {
            return reader.Enum(entry.phase, sim_world::GamePhase::Ending) &&
                   reader.Fields(entry.context_id, entry.flags);
        };
        constexpr RecordLimits kPhaseDepth{.minimum = 1u, .maximum = sim_world::PhaseStack::kDefaultMaxDepth};
        if (!r.Fields(tick_count, cut_epoch, accum_sec, active_shop_id, time_of_day, interior, rng_state) ||
            !ReadPolicy(r, policy) || !r.Records(phases, read_phase, kPhaseDepth)) {
            return false;
        }
        return r.Fields(title.menu_cursor, title.elapsed_ticks, title.new_game_started) &&
               r.Fields(camp.menu_cursor, camp.item, camp.member, camp.rest_count, camp.elapsed_ticks) &&
               r.Fields(shop.selected_stock_index, shop.sell_mode, shop.quantity, shop.transactions_completed,
                        shop.last_zenny_delta, shop.elapsed_ticks) &&
               shop.quantity > 0 && shop.quantity <= std::numeric_limits<i32>::max() && ReadOrders(r, battle) &&
               r.Fields(world_map.steps_taken, world_map.elapsed_ticks, world_map.field_counter,
                        world_map.last_encounter_triggered, world_map.last_boat_arrived) &&
               r.Fields(village.selected_fairy_slot, village.selected_room_index, village.elapsed_ticks,
                        village.village_ticks_run) &&
               r.Fields(cutscene.elapsed_ticks, cutscene.steps_executed, cutscene.completed) &&
               r.Fields(ending.credits_tick, ending.total_credits_ticks, ending.scroll_progress,
                        ending.credits_complete);
    }

    bool RestorePhases(sim_world::PhaseStack& stack) const {
        const auto& root = phases.front();
        if (root.flags != 0u) {
            const auto replace =
                stack.Execute({sim_world::PhaseTransitionOp::Replace, root.phase, root.context_id, root.flags});
            if (!replace.executed) return false;
        }
        for (usize i = 1u; i < phases.size(); ++i) {
            const auto& entry = phases[i];
            const auto push =
                stack.Execute({sim_world::PhaseTransitionOp::Push, entry.phase, entry.context_id, entry.flags});
            if (!push.executed) return false;
        }
        return true;
    }
};

struct StagedSessionBody {
    sim_party::PartySimulationState party{};
    sim_world::WorldNavState world{};
    sim_battle::BattleState battle{};
    sim_minigames::FishingState fishing{};
    sim_minigames::FairyVillageState village{};
    StagedFieldData field{};
    StagedDialogueData dialogue{};
    std::vector<ChrysmCrystalProp> chrysm{};
    std::vector<DragonGeneProp> genes{};

    bool Read(PodReader& r, u32 flags) {
        return ReadPartyState(r, party) && ReadWorldState(r, world) && ReadBattleState(r, battle) &&
               ReadFishingState(r, fishing) && ReadFairyVillageState(r, village) && ReadFieldState(r, field) &&
               ReadDialogueState(r, dialogue) && ReadProps(r, chrysm, genes) &&
               ((flags & kFlagFieldMotion) == 0u || ReadFieldMotion(r, field)) &&
               ((flags & kBattleContinuation) == 0u || ReadBattleContinuation(r, battle)) &&
               ((flags & kCameraPan) == 0u || TransferCameraPan(r, field.cam)) &&
               ((flags & kFieldRoutes) == 0u || ((flags & kFlagFieldMotion) && ReadRoutes(r, field))) &&
               r.Remaining() == 0u;
    }

    ActorCaptureContext ActorSources(const sim_field::FieldEngine& restored_field,
                                     const data::PrototypeCatalog& catalog) const {
        return {
            .field = &restored_field,
            .battle = &battle,
            .fishing = &fishing,
            .party = &party,
            .world_nav = &world,
            .fairy_village = &village,
            .catalog = &catalog,
        };
    }
};

sim_field::FieldEngine RestoreField(StagedFieldData&& src) {
    // Load without the previous area's services, pending events or actor limits.
    sim_field::FieldEngine field{};
    const i32 sx = src.party_members.empty() ? 0 : src.party_members[0u].x_fixed;
    const i32 sy = src.party_members.empty() ? 0 : src.party_members[0u].y_fixed;
    const u8 sf = src.party_members.empty() ? 0u : src.party_members[0u].facing;
    (void)field.LoadArea(src.area_id, std::move(src.map), sx, sy, sf);
    field.SetGameFlags(src.game_flags);
    field.Camera().State() = src.cam;
    field.Sequencer().State() = src.scenario;
    field.PartyMembers() = std::move(src.party_members);
    for (const auto& a : src.actors) (void)field.Actors().Spawn(a);
    return field;
}

} // namespace

bool ModernGameSession::SerializeModernState(std::vector<::core::byte>& out_bytes) const {
    std::vector<::core::byte> payload;
    constexpr usize kInitialPayloadBytes = 2048u;
    payload.reserve(kInitialPayloadBytes);
    PodWriter w(payload);

    // Leading tick_count matches DecompGameHost::LoadPodFallbackSnapshot('OBM3') header preview.
    w.Val(m_tick_count);
    w.Val(m_cut_epoch);
    w.Val(m_accumulator_sec);
    w.Val(m_active_shop_id);
    w.Val(m_time_of_day);
    w.Val(m_interior);
    w.Val(m_rng.state);
    WritePolicy(w, m_policy);

    WritePhaseStack(w, m_phases.Entries());
    WritePhaseStates(w, m_title_state, m_camp_state, m_shop_state, m_battle_state, m_world_map_state,
                     m_fairy_village_state, m_cutscene_state, m_ending_state);
    WritePartyState(w, m_party);
    WriteWorldState(w, m_world.State());
    WriteBattleState(w, m_battle.State());
    WriteFishingState(w, m_fishing.State());
    WriteFairyVillageState(w, m_fairy_village.State());
    WriteFieldState(w, m_field);
    WriteDialogueState(w, m_dialogue.State());
    WriteProps(w, m_chrysm_props, m_dragon_gene_props);
    WriteFieldMotion(w, m_field, m_walk_ticks);
    u32 flags = kFlagFieldMotion | (m_policy.IsVanilla() ? kModernStateFlagVanilla : 0u);
    if (!m_battle.State().combatants.empty()) {
        flags |= kBattleContinuation;
        if (!WriteBattleContinuation(w, m_battle.State())) return false;
    }

    if (m_field.Camera().State().pan.active) {
        flags |= kCameraPan;
        if (!TransferCameraPan(w, m_field.Camera().State())) return false;
    }

    if (std::ranges::any_of(m_field.Actors().Values(), [](const auto& a) { return a.route.has_value(); })) {
        flags |= kFieldRoutes;
        if (!WriteRoutes(w, m_field)) return false;
    }

    if (payload.size() > std::numeric_limits<u32>::max()) return false;
    std::array<::core::byte, kPrefixBytes> prefix{};
    ::core::StoreLe<u32>(prefix.data(), kModernStateMagic);
    ::core::StoreLe<u32>(prefix.data() + kVersionOffset, kModernStateVersion);
    ::core::StoreLe<u32>(prefix.data() + kFlagsOffset, flags);
    ::core::StoreLe<u32>(prefix.data() + kPayloadSizeOffset, static_cast<u32>(payload.size()));

    ::core::SHA256Hasher hasher{};
    hasher.Update(::core::ByteSpan{prefix.data(), prefix.size()});
    hasher.Update(::core::ByteSpan{payload.data(), payload.size()});
    const ::core::SHA256Digest digest = hasher.Finalize();

    out_bytes.clear();
    out_bytes.reserve(kHeaderBytes + payload.size());
    PodWriter env(out_bytes);
    env.AppendRaw(prefix.data(), prefix.size());
    env.AppendRaw(digest.data(), digest.size());
    env.AppendRaw(payload.data(), payload.size());
    return true;
}

bool ModernGameSession::DeserializeModernState(::core::Span<const ::core::byte> bytes) {
    return DeserializeModernStateIf(bytes, {});
}

bool ModernGameSession::DeserializeModernStateIf(::core::Span<const ::core::byte> bytes,
                                                 const std::function<bool(u16)>& prepare_area) {
    const auto payload = VerifiedPayload(bytes);
    if (!payload) return false;
    PodReader r(payload->bytes);
    StagedSessionHeader header{};
    if (!header.Read(r)) return false;

    StagedSessionBody body{};
    if (!body.Read(r, payload->flags)) return false;

    const auto& root = header.phases.front();
    sim_world::PhaseStack staged_phases(root.phase, root.context_id);
    if (!header.RestorePhases(staged_phases)) return false;
    auto field = RestoreField(std::move(body.field));
    auto dialogue = m_dialogue;
    RestoreDialogueStepper(dialogue, body.dialogue);
    auto context = body.ActorSources(field, m_catalog);
    context.phase = staged_phases.Current();
    if (header.policy.hd_lighting && context.phase == sim_world::GamePhase::Battle) context.field = nullptr;
    context.tick = header.tick_count;
    // A restore can replay the same tick before the next draw. Keep renderer history local to the live session.
    context.cut_epoch = m_curr_actors.cut_epoch + 1u;
    auto actors = SceneProjector::CaptureActors(context);
    auto previous = actors;
    if (prepare_area && !prepare_area(field.CurrentAreaId())) return false;

    m_policy = header.policy;
    m_tick_count = header.tick_count;
    m_cut_epoch = header.cut_epoch;
    m_accumulator_sec = header.accum_sec;
    m_active_shop_id = header.active_shop_id;
    m_time_of_day = header.time_of_day;
    m_interior = header.interior;
    m_rng.Seed(header.rng_state);
    m_phases = std::move(staged_phases);
    m_title_state = header.title;
    m_camp_state = header.camp;
    m_shop_state = header.shop;
    m_battle_state = header.battle;
    m_world_map_state = header.world_map;
    m_fairy_village_state = header.village;
    m_cutscene_state = header.cutscene;
    m_ending_state = header.ending;
    m_party = std::move(body.party);
    m_world.State() = body.world;
    m_battle.MutableState() = std::move(body.battle);
    m_fishing.MutableState() = std::move(body.fishing);
    m_fairy_village.MutableState() = std::move(body.village);

    m_walk_ticks = body.field.walk_ticks;
    m_field = std::move(field);
    m_dialogue = std::move(dialogue);
    m_curr_actors = std::move(actors);
    m_prev_actors = std::move(previous);

    m_chrysm_props = std::move(body.chrysm);
    m_dragon_gene_props = std::move(body.genes);
    m_pending_field_audio.clear();
    m_pending_fishing_audio.clear();

    SyncSubsystemPolicies();
    return true;
}

} // namespace bof3::view
