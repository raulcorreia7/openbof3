#include <bof3/view/modern_game_session.hpp>
#include <engine/core/bytes.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <limits>
#include <type_traits>
#include <vector>

namespace bof3::view {

namespace {

inline constexpr usize kHeaderBytes = 48u; // magic(4) + version(4) + flags(4) + payload_size(4) + sha256(32)
inline constexpr usize kMaxVecCount = 131072u;
inline constexpr usize kMaxStrLen = 65536u;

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

    template <usize N> void Bytes(const std::array<u8, N>& arr) { AppendRaw(arr.data(), N); }

private:
    std::vector<::core::byte>& m_out;
};

class PodReader {
public:
    explicit PodReader(::core::ByteSpan data) noexcept : m_r(data) {}

    [[nodiscard]] bool Ok() const noexcept { return m_ok; }
    [[nodiscard]] usize Remaining() const noexcept { return m_r.Remaining(); }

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
        } else if constexpr (std::is_same_v<T, Str>) {
            const auto len = m_r.Le<u32>();
            if (!len || *len > kMaxStrLen) return Fail();
            const auto sp = m_r.Take(*len);
            if (!sp) return Fail();
            dst.assign(reinterpret_cast<const char*>(sp->data()), sp->size());
        } else if constexpr (std::is_same_v<T, std::vector<u32>>) {
            const auto n = m_r.Le<u32>();
            if (!n || *n > kMaxVecCount) return Fail();
            dst.resize(*n);
            for (u32& elem : dst) {
                const auto v = m_r.Le<u32>();
                if (!v) return Fail();
                elem = *v;
            }
        } else if constexpr (std::is_same_v<T, std::vector<u8>>) {
            const auto n = m_r.Le<u32>();
            if (!n || *n > kMaxVecCount) return Fail();
            const auto sp = m_r.Take(*n);
            if (!sp) return Fail();
            dst.resize(*n);
            if (*n > 0u) std::memcpy(dst.data(), sp->data(), *n);
        } else {
            using U = std::make_unsigned_t<T>;
            const auto v = m_r.Le<U>();
            if (!v) return Fail();
            dst = static_cast<T>(*v);
        }
        return true;
    }

    template <typename E> bool Enum(E& dst, E max_valid) noexcept {
        std::underlying_type_t<E> raw{};
        if (!Val(raw) || raw > static_cast<std::underlying_type_t<E>>(max_valid)) return Fail();
        dst = static_cast<E>(raw);
        return true;
    }

    template <usize N> bool Bytes(std::array<u8, N>& dst) noexcept {
        if (!m_ok) return false;
        const auto sp = m_r.Take(N);
        if (!sp) return Fail();
        std::memcpy(dst.data(), sp->data(), N);
        return true;
    }

private:
    bool Fail() noexcept {
        m_ok = false;
        return false;
    }

    ::core::ByteReader m_r;
    bool m_ok = true;
};

void WritePolicy(PodWriter& w, const EnhancementPolicy& p) {
    u32 flags = 0u;
    const std::array<bool, 13u> bits{{
        p.widescreen,
        p.hd_lighting,
        p.sprite_composition,
        p.mod_hooks,
        p.i18n,
        p.rmlui_overlay,
        p.extended_limits,
        p.cascaded_shadows,
        p.contact_ao_capsules,
        p.suppress_painted_ovals,
        p.pbr_materials,
        p.subtick_interpolation,
        p.low_gpu_fishing_fallback,
    }};
    for (usize i = 0u; i < bits.size(); ++i) {
        if (bits[i]) flags |= 1u << static_cast<u32>(i);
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
    if (!r.Val(flags) || !r.Val(p.shadow_map_resolution) || !r.Val(p.shadow_cascade_count) ||
        !r.Val(p.shadow_pcf_radius) || !r.Val(p.shadow_normal_offset_bias) || !r.Val(p.shadow_slope_depth_bias) ||
        !r.Val(p.target_refresh_hz)) {
        return false;
    }
    p.widescreen = (flags & (1u << 0u)) != 0u;
    p.hd_lighting = (flags & (1u << 1u)) != 0u;
    p.sprite_composition = (flags & (1u << 2u)) != 0u;
    p.mod_hooks = (flags & (1u << 3u)) != 0u;
    p.i18n = (flags & (1u << 4u)) != 0u;
    p.rmlui_overlay = (flags & (1u << 5u)) != 0u;
    p.extended_limits = (flags & (1u << 6u)) != 0u;
    p.cascaded_shadows = (flags & (1u << 7u)) != 0u;
    p.contact_ao_capsules = (flags & (1u << 8u)) != 0u;
    p.suppress_painted_ovals = (flags & (1u << 9u)) != 0u;
    p.pbr_materials = (flags & (1u << 10u)) != 0u;
    p.subtick_interpolation = (flags & (1u << 11u)) != 0u;
    p.low_gpu_fishing_fallback = (flags & (1u << 12u)) != 0u;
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

bool ReadPartyState(PodReader& r, sim_party::PartySimulationState& p) {
    u32 roster_n = 0u;
    if (!r.Val(roster_n) || roster_n > kMaxVecCount) return false;
    p.roster.resize(roster_n);
    for (auto& c : p.roster) {
        if (!r.Val(c.record_slot) || !r.Val(c.character_id) || !r.Val(c.name) || !r.Val(c.level) || !r.Val(c.exp) ||
            !r.Val(c.status) || !r.Val(c.party_flags) || !r.Val(c.hp) || !r.Val(c.ap) || !r.Val(c.willpower) ||
            !r.Val(c.inoculations) || !r.Val(c.fatigue) || !r.Val(c.master_id) || !r.Val(c.master_enroll_level) ||
            !r.Val(c.master_mods.hp) || !r.Val(c.master_mods.ap) || !r.Val(c.master_mods.power) ||
            !r.Val(c.master_mods.defense) || !r.Val(c.master_mods.agility) || !r.Val(c.master_mods.intelligence) ||
            !r.Val(c.equip.weapon) || !r.Val(c.equip.shield) || !r.Val(c.equip.helmet) || !r.Val(c.equip.armor) ||
            !r.Val(c.equip.accessories) || !ReadCharStats(r, c.base_stats) || !ReadCharStats(r, c.derived_stats) ||
            !r.Val(c.abilities.healing) || !r.Val(c.abilities.assist) || !r.Val(c.abilities.attack) ||
            !r.Val(c.abilities.skill)) {
            return false;
        }
    }
    if (!r.Val(p.field_order) || !r.Val(p.battle_order) || !r.Val(p.formation) || !r.Val(p.party_menu_flags) ||
        !r.Val(p.zenny) || !r.Val(p.total_zenny_earned)) {
        return false;
    }
    for (auto& cat : p.inventory.categories) {
        u32 n = 0u;
        if (!r.Val(n) || n > kMaxVecCount) return false;
        cat.resize(n);
        for (auto& st : cat) {
            if (!r.Val(st.item_id) || !r.Val(st.count)) return false;
        }
    }
    if (!r.Val(p.inventory.vital_items) || !r.Val(p.inventory.ability_stock) || !r.Val(p.unlocked_genes_mask) ||
        !r.Val(p.extra_unlocked_genes) || !r.Bytes(p.recorded_gene_combos) || !r.Bytes(p.masters_met) ||
        !r.Bytes(p.masters_apprenticed) || !r.Val(p.master_battle_streak)) {
        return false;
    }
    for (u32& word : p.learned_abilities_bits) {
        if (!r.Val(word)) return false;
    }
    return r.Val(p.extra_learned_abilities) && r.Bytes(p.scene_event_flags) && r.Bytes(p.char_stat_bonuses) &&
           r.Val(p.area_id) && r.Val(p.entry_x_fixed) && r.Val(p.entry_y_fixed) && r.Val(p.entry_facing) &&
           r.Val(p.window_style) && r.Val(p.window_clut) && r.Val(p.emi_loaded_character_index) &&
           r.Val(p.game_flags) && r.Val(p.play_hours) && r.Val(p.play_minutes) && r.Val(p.play_seconds) &&
           r.Val(p.play_frames) && r.Val(p.battle_count) && r.Val(p.chests_opened) && r.Val(p.search_spots_found) &&
           r.Val(p.fishing_sessions) && r.Bytes(p.script_vars);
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
    return r.Val(ws.current_area_id) && r.Val(ws.x_fixed) && r.Val(ws.y_fixed) && r.Val(ws.facing) &&
           r.Val(ws.compass_heading) && r.Enum(ws.travel_mode, sim_world::TravelMode::DesertCrossing) &&
           r.Val(ws.boat_unlocked) && r.Val(ws.has_sea_charts) && r.Val(ws.active_boat_route_id) &&
           r.Val(ws.voyage_steps_remaining) && r.Val(ws.encounter_steps) && r.Val(ws.encounter_threshold) &&
           r.Val(ws.encounters_disabled) && r.Val(ws.world_banner_state) && r.Val(ws.return_point.x_fixed) &&
           r.Val(ws.return_point.y_fixed) && r.Val(ws.return_point.area_id) && r.Val(ws.return_point.facing) &&
           r.Val(ws.return_point.pending) && r.Val(ws.desert.clock) && r.Val(ws.desert.days) &&
           r.Val(ws.desert.water_reserve) && r.Val(ws.desert.drain_counter) && r.Val(ws.desert.fatigue_hits) &&
           r.Val(ws.desert.hp_drain_ticks) && r.Val(ws.desert.is_night) && r.Val(ws.desert.manmo_triggered) &&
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

bool ReadBattleState(PodReader& r, sim_battle::BattleState& b) {
    u32 cursor = 0u;
    if (!r.Val(b.encounter_id) || !r.Val(b.area_id) || !r.Val(b.scripted) || !r.Val(b.surprise) ||
        !r.Enum(b.formation, sim_battle::PartyFormation::Refuge) || !r.Val(b.formation_applied) ||
        !r.Val(b.has_midas_stone) || !r.Enum(b.phase, sim_battle::BattlePhase::Finished) ||
        !r.Enum(b.outcome, sim_battle::BattleOutcome::Escaped) || !r.Val(b.round) || !r.Val(b.escape_attempts) ||
        !r.Val(b.action_lock) || !r.Val(b.enemy_event_selector) ||
        !r.Enum(b.ex_turn_mode, sim_battle::ExTurnMode::Both) || !r.Val(b.influence_active) ||
        !r.Val(b.influence_battler_slot) || !r.Val(b.influence_target_slot) || !r.Val(b.initial_enemy_count) ||
        !r.Val(b.living_party_count) || !r.Val(b.living_enemy_count) || !r.Val(b.reward_exp) ||
        !r.Val(b.reward_zenny) || !r.Val(b.rng.state) || !r.Val(cursor) || !r.Val(b.turn_order) ||
        !r.Val(b.learned_ability_bits)) {
        return false;
    }
    b.turn_cursor = cursor;

    u32 drop_n = 0u;
    if (!r.Val(drop_n) || drop_n > kMaxVecCount) return false;
    b.drops.resize(drop_n);
    for (auto& d : b.drops) {
        if (!r.Val(d.item_id) || !r.Val(d.category) || !r.Val(d.count)) return false;
    }

    u32 comb_n = 0u;
    if (!r.Val(comb_n) || comb_n > kMaxVecCount) return false;
    b.combatants.resize(comb_n);
    for (auto& c : b.combatants) {
        if (!r.Val(c.slot) || !r.Enum(c.side, sim_battle::CombatantSide::Enemy) || !r.Val(c.prototype_id) ||
            !r.Val(c.name) || !r.Val(c.character_id) || !r.Val(c.enemy_family) || !r.Val(c.boss_special_id) ||
            !r.Val(c.is_boss) || !r.Val(c.active) || !r.Val(c.escaped) || !r.Val(c.identified) || !r.Val(c.level) ||
            !r.Val(c.hp) || !r.Val(c.max_hp) || !r.Val(c.ap) || !r.Val(c.max_ap) || !r.Val(c.fatigue) ||
            !r.Val(c.willpower) || !ReadBattlerStats(r, c.base) || !ReadBattlerStats(r, c.stats)) {
            return false;
        }
        for (auto& sm : c.stat_multipliers) {
            if (!r.Val(sm)) return false;
        }
        if (!r.Val(c.status) || !r.Val(c.weapon_elements) || !r.Val(c.defending) || !r.Val(c.examining) ||
            !r.Val(c.examine_target_slot) || !r.Val(c.choice_ai) || !r.Val(c.event_flags) || !r.Val(c.reward_exp) ||
            !r.Val(c.reward_zenny)) {
            return false;
        }
        for (u32& sk : c.ai_skills) {
            if (!r.Val(sk)) return false;
        }
        if (!r.Val(c.known_abilities) || !r.Val(c.learned_skills) || !r.Val(c.dragon.active) ||
            !r.Val(c.dragon.form_id) || !r.Val(c.dragon.palette_id) || !r.Val(c.dragon.initial_ap_cost) ||
            !r.Val(c.dragon.per_round_ap_upkeep) || !r.Val(c.dragon.saved_max_hp) || !r.Val(c.dragon.saved_max_ap) ||
            !ReadBattlerStats(r, c.dragon.saved_base) || !r.Val(c.dragon.saved_abilities)) {
            return false;
        }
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
    if (!r.Enum(fs.phase, sim_minigames::FishingPhase::Escaped) || !r.Val(fs.rod_index) || !r.Val(fs.lure_index) ||
        !r.Val(fs.lure_stock) || !r.Val(fs.frame_count) || !r.Val(fs.cast_gauge.pos) ||
        !r.Val(fs.cast_gauge.step_delta) || !r.Val(fs.cast_gauge.quad_velocity) || !r.Val(fs.lure.pos_x) ||
        !r.Val(fs.lure.pos_y) || !r.Val(fs.lure.target_y) || !r.Val(fs.gauge_center) || !r.Val(fs.gauge_vel) ||
        !r.Val(fs.gauge_auto_timer) || !r.Val(fs.reel_selection) || !r.Val(fs.reel_burst_timer) ||
        !r.Enum(fs.reel_mode, sim_minigames::FishingReelMode::Fast) ||
        !r.Enum(fs.prev_reel_mode, sim_minigames::FishingReelMode::Fast) || !r.Val(fs.hooked_fish_index)) {
        return false;
    }
    u32 fish_n = 0u;
    if (!r.Val(fish_n) || fish_n > kMaxVecCount) return false;
    fs.pond_fish.resize(fish_n);
    for (auto& f : fs.pond_fish) {
        if (!r.Val(f.active) || !r.Val(f.species_index) || !r.Val(f.fish_row) || !r.Val(f.heading) || !r.Val(f.pos_x) ||
            !r.Val(f.pos_y) || !r.Val(f.depth_z) || !r.Val(f.vel_x) || !r.Val(f.vel_y) || !r.Val(f.pull_vel) ||
            !r.Val(f.fight_depth) || !r.Val(f.reel_nudge) || !r.Val(f.tension_frames) || !r.Val(f.ai_timer) ||
            !r.Val(f.fight_mode) || !r.Val(f.jump_frames) || !r.Val(f.stamina_delta) || !r.Val(f.stamina) ||
            !r.Val(f.stamina_max) || !r.Val(f.length_cm)) {
            return false;
        }
    }
    for (u32& c : fs.best_catches) {
        if (!r.Val(c)) return false;
    }
    for (u32& c : fs.caught_bag) {
        if (!r.Val(c)) return false;
    }
    return r.Val(fs.last_caught_species) && r.Val(fs.last_caught_length) && r.Val(fs.last_catch_points) &&
           r.Val(fs.last_catch_new_record) && r.Val(fs.total_catches) && r.Val(fs.sessions_completed) &&
           r.Val(fs.equipped_rod_name) && r.Val(fs.equipped_lure_name);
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
    if (!r.Val(fv.initialized) || !r.Val(fv.food_stock) || !r.Val(fv.culture) || !r.Val(fv.job_progress) ||
        !r.Val(fv.clear_power) || !r.Val(fv.build_power) || !r.Val(fv.area_stage) || !r.Val(fv.last_battle_count)) {
        return false;
    }
    for (u32& t : fv.group_timers) {
        if (!r.Val(t)) return false;
    }
    for (auto& row : fv.fortune_messages) {
        for (u16& m : row) {
            if (!r.Val(m)) return false;
        }
    }
    u32 f_n = 0u;
    if (!r.Val(f_n) || f_n > kMaxVecCount) return false;
    fv.fairies.resize(f_n);
    for (auto& f : fv.fairies) {
        if (!r.Val(f.active) || !r.Val(f.job_type) || !r.Val(f.record_state) || !r.Val(f.copy_slot_state) ||
            !r.Val(f.progress_anchor) || !r.Val(f.archetype_index) || !r.Val(f.name) || !r.Bytes(f.stats)) {
            return false;
        }
    }
    u32 rm_n = 0u;
    if (!r.Val(rm_n) || rm_n > kMaxVecCount) return false;
    fv.rooms.resize(rm_n);
    for (auto& rm : fv.rooms) {
        if (!r.Enum(rm.type, sim_minigames::FairyRoomType::Copy) || !r.Val(rm.subtype) || !r.Val(rm.style) ||
            !r.Val(rm.level) || !r.Val(rm.timer_anchor)) {
            return false;
        }
    }
    return r.Val(fv.inn_rest_count) && r.Val(fv.casino_games_played) && r.Val(fv.casino_net_zenny);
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

struct StagedFieldData {
    u16 area_id = 0u;
    u16 game_flags = 0u;
    sim_field::FieldMapGrid map{};
    sim_field::FieldCameraState cam{};
    sim_field::ScenarioProgressState scenario{};
    std::vector<sim_field::FieldPartyMember> party_members{};
    std::vector<sim_field::FieldActorRecord> actors{};
};

bool ReadFieldState(PodReader& r, StagedFieldData& out) {
    u8 width = 0u;
    u8 height = 0u;
    u16 scroll_seat = 0u;
    if (!r.Val(out.area_id) || !r.Val(out.game_flags) || !r.Val(width) || !r.Val(height) || !r.Val(scroll_seat)) {
        return false;
    }
    if (width > 0u && height > 0u) {
        out.map.Resize(width, height);
        out.map.SetScrollSeat(scroll_seat);
        const u32 total = static_cast<u32>(width) * static_cast<u32>(height);
        for (u32 idx = 0u; idx < total; ++idx) {
            auto* t = out.map.TileAt(static_cast<i32>(idx % width), static_cast<i32>(idx / width));
            if (t == nullptr) return false;
            for (auto& c : t->corners) {
                if (!r.Val(c)) return false;
            }
            if (!r.Val(t->code) || !r.Val(t->grid) || !r.Val(t->height_offset)) return false;
        }
    }
    if (!r.Val(out.cam.angle.vx) || !r.Val(out.cam.angle.vy) || !r.Val(out.cam.angle.vz) ||
        !r.Val(out.cam.scroll_x_fixed) || !r.Val(out.cam.scroll_y_fixed) || !r.Val(out.cam.height) ||
        !r.Val(out.cam.offset_x) || !r.Val(out.cam.offset_y) || !r.Val(out.cam.offset_z) ||
        !r.Val(out.scenario.scenario_id) || !r.Val(out.scenario.flags) || !r.Val(out.scenario.mode) ||
        !r.Val(out.scenario.staged_actor_slot) || !r.Val(out.scenario.step) || !r.Val(out.scenario.sub_step) ||
        !r.Val(out.scenario.timer) || !r.Val(out.scenario.last_encounter_steps)) {
        return false;
    }
    u32 pm_n = 0u;
    if (!r.Val(pm_n) || pm_n > kMaxVecCount) return false;
    out.party_members.resize(pm_n);
    for (auto& pm : out.party_members) {
        if (!r.Val(pm.slot) || !r.Val(pm.character_id) || !r.Val(pm.x_fixed) || !r.Val(pm.y_fixed) ||
            !r.Val(pm.z_fixed) || !r.Val(pm.facing) || !r.Val(pm.speed_index) ||
            !r.Enum(pm.motion_mode, sim_field::MemberMotionMode::Falling) || !r.Val(pm.hidden) ||
            !r.Val(pm.offscreen)) {
            return false;
        }
    }
    u32 act_n = 0u;
    if (!r.Val(act_n) || act_n > kMaxVecCount) return false;
    out.actors.resize(act_n);
    for (auto& a : out.actors) {
        if (!r.Val(a.slot_index) || !r.Val(a.scene_record_id) || !r.Val(a.flags) || !r.Val(a.direction) ||
            !r.Val(a.x_fixed) || !r.Val(a.y_fixed) || !r.Val(a.z_fixed) || !r.Val(a.mirror) || !r.Val(a.half_width) ||
            !r.Val(a.half_height) || !r.Val(a.is_party_actor) || !r.Val(a.character_id)) {
            return false;
        }
    }
    return true;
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
    u32 ch_n = 0u;
    if (!r.Enum(ds.mode, sim_world::DialogueStepMode::Finished) || !r.Val(ds.dialogue_id) || !r.Val(ds.i18n_key) ||
        !r.Val(ds.resolved_text) || !r.Val(ch_n) || ch_n > kMaxVecCount) {
        return false;
    }
    ds.choices.resize(ch_n);
    for (auto& ch : ds.choices) {
        if (!r.Val(ch)) return false;
    }
    return r.Val(ds.current_page) && r.Val(ds.revealed_clusters) && r.Val(ds.selected_choice);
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

void WritePhaseStates(PodWriter& w, const TitlePhaseState& t, const CampPhaseState& c, const ShopPhaseState& s,
                      const BattlePhaseState& b, const WorldMapPhaseState& wm, const FairyVillagePhaseState& f,
                      const CutscenePhaseState& cs, const EndingPhaseState& e) {
    w.Val(t.menu_cursor);
    w.Val(t.elapsed_ticks);
    w.Val(t.new_game_started);
    w.Val(c.menu_cursor);
    w.Val(c.rest_count);
    w.Val(c.elapsed_ticks);
    w.Val(s.selected_stock_index);
    w.Val(s.sell_mode);
    w.Val(s.transactions_completed);
    w.Val(s.last_zenny_delta);
    w.Val(s.elapsed_ticks);
    w.Val(b.command_cursor);
    w.Val(b.rounds_stepped);
    w.Val(b.elapsed_ticks);
    w.Val(b.pending_finish_ticks);
    w.Val(wm.steps_taken);
    w.Val(wm.elapsed_ticks);
    w.Val(wm.field_counter);
    w.Val(wm.last_encounter_triggered);
    w.Val(wm.last_boat_arrived);
    w.Val(f.selected_fairy_slot);
    w.Val(f.selected_room_index);
    w.Val(f.elapsed_ticks);
    w.Val(f.village_ticks_run);
    w.Val(cs.elapsed_ticks);
    w.Val(cs.steps_executed);
    w.Val(cs.completed);
    w.Val(e.credits_tick);
    w.Val(e.total_credits_ticks);
    w.Val(e.scroll_progress);
    w.Val(e.credits_complete);
}

bool ReadPhaseStates(PodReader& r, TitlePhaseState& t, CampPhaseState& c, ShopPhaseState& s, BattlePhaseState& b,
                     WorldMapPhaseState& wm, FairyVillagePhaseState& f, CutscenePhaseState& cs,
                     EndingPhaseState& e) noexcept {
    return r.Val(t.menu_cursor) && r.Val(t.elapsed_ticks) && r.Val(t.new_game_started) && r.Val(c.menu_cursor) &&
           r.Val(c.rest_count) && r.Val(c.elapsed_ticks) && r.Val(s.selected_stock_index) && r.Val(s.sell_mode) &&
           r.Val(s.transactions_completed) && r.Val(s.last_zenny_delta) && r.Val(s.elapsed_ticks) &&
           r.Val(b.command_cursor) && r.Val(b.rounds_stepped) && r.Val(b.elapsed_ticks) &&
           r.Val(b.pending_finish_ticks) && r.Val(wm.steps_taken) && r.Val(wm.elapsed_ticks) &&
           r.Val(wm.field_counter) && r.Val(wm.last_encounter_triggered) && r.Val(wm.last_boat_arrived) &&
           r.Val(f.selected_fairy_slot) && r.Val(f.selected_room_index) && r.Val(f.elapsed_ticks) &&
           r.Val(f.village_ticks_run) && r.Val(cs.elapsed_ticks) && r.Val(cs.steps_executed) && r.Val(cs.completed) &&
           r.Val(e.credits_tick) && r.Val(e.total_credits_ticks) && r.Val(e.scroll_progress) &&
           r.Val(e.credits_complete);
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
    u32 chrysm_n = 0u;
    if (!r.Val(chrysm_n) || chrysm_n > kMaxVecCount) return false;
    chrysm.resize(chrysm_n);
    for (auto& p : chrysm) {
        if (!r.Val(p.entity_id) || !r.Val(p.position.x) || !r.Val(p.position.y) || !r.Val(p.position.z) ||
            !r.Val(p.half_extents.x) || !r.Val(p.half_extents.y) || !r.Val(p.half_extents.z) ||
            !r.Val(p.broken_shard) || !r.Val(p.albedo_tex_id) || !r.Val(p.normal_tex_id)) {
            return false;
        }
    }
    u32 gene_n = 0u;
    if (!r.Val(gene_n) || gene_n > kMaxVecCount) return false;
    genes.resize(gene_n);
    for (auto& p : genes) {
        if (!r.Val(p.entity_id) || !r.Val(p.gene_id) || !r.Val(p.position.x) || !r.Val(p.position.y) ||
            !r.Val(p.position.z) || !r.Val(p.radius) || !r.Val(p.reactivity) || !r.Val(p.albedo_tex_id) ||
            !r.Val(p.normal_tex_id)) {
            return false;
        }
    }
    return true;
}

} // namespace

bool ModernGameSession::SerializeModernState(std::vector<::core::byte>& out_bytes) const {
    std::vector<::core::byte> payload;
    payload.reserve(2048u);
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

    const auto entries = m_phases.Entries();
    w.Val(static_cast<u32>(entries.size()));
    for (const auto& entry : entries) {
        w.Val(entry.phase);
        w.Val(entry.context_id);
        w.Val(entry.flags);
    }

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

    if (payload.size() > std::numeric_limits<u32>::max()) return false;
    std::array<::core::byte, 16u> prefix{};
    const u32 flags = m_policy.IsVanilla() ? kModernStateFlagVanilla : 0u;
    ::core::StoreLe<u32>(prefix.data() + 0u, kModernStateMagic);
    ::core::StoreLe<u32>(prefix.data() + 4u, kModernStateVersion);
    ::core::StoreLe<u32>(prefix.data() + 8u, flags);
    ::core::StoreLe<u32>(prefix.data() + 12u, static_cast<u32>(payload.size()));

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
    if (bytes.size() < kHeaderBytes) return false;
    const u32 magic = ::core::LoadLe<u32>(bytes.data() + 0u);
    const u32 version = ::core::LoadLe<u32>(bytes.data() + 4u);
    const u32 payload_size = ::core::LoadLe<u32>(bytes.data() + 12u);
    if (magic != kModernStateMagic || version != kModernStateVersion) return false;
    if (static_cast<usize>(payload_size) != bytes.size() - kHeaderBytes) return false;

    const ::core::ByteSpan prefix = bytes.subspan(0u, 16u);
    const ::core::ByteSpan stored_digest = bytes.subspan(16u, ::core::kSha256DigestSize);
    const ::core::ByteSpan payload = bytes.subspan(kHeaderBytes, payload_size);

    ::core::SHA256Hasher hasher{};
    hasher.Update(prefix);
    hasher.Update(payload);
    const ::core::SHA256Digest computed = hasher.Finalize();
    const ::core::ByteSpan computed_span{reinterpret_cast<const ::core::byte*>(computed.data()), computed.size()};
    if (!::core::ConstantTimeEqual(stored_digest, computed_span)) return false;

    PodReader r(payload);
    u64 tick_count = 0u;
    u64 cut_epoch = 1u;
    f64 accum_sec = 0.0;
    u32 active_shop_id = 0u;
    f32 time_of_day = 0.35f;
    bool interior = false;
    u32 rng_state = 1u;
    EnhancementPolicy policy{};
    if (!r.Val(tick_count) || !r.Val(cut_epoch) || !r.Val(accum_sec) || !r.Val(active_shop_id) || !r.Val(time_of_day) ||
        !r.Val(interior) || !r.Val(rng_state) || !ReadPolicy(r, policy)) {
        return false;
    }

    u32 phase_count = 0u;
    if (!r.Val(phase_count) || phase_count == 0u || phase_count > sim_world::PhaseStack::kDefaultMaxDepth) return false;
    std::vector<sim_world::PhaseEntry> phase_entries(phase_count);
    for (auto& e : phase_entries) {
        if (!r.Enum(e.phase, sim_world::GamePhase::Ending) || !r.Val(e.context_id) || !r.Val(e.flags)) return false;
    }

    TitlePhaseState title_s{};
    CampPhaseState camp_s{};
    ShopPhaseState shop_s{};
    BattlePhaseState battle_s{};
    WorldMapPhaseState world_map_s{};
    FairyVillagePhaseState fairy_s{};
    CutscenePhaseState cutscene_s{};
    EndingPhaseState ending_s{};
    sim_party::PartySimulationState party_s{};
    sim_world::WorldNavState world_s{};
    sim_battle::BattleState b_s{};
    sim_minigames::FishingState f_s{};
    sim_minigames::FairyVillageState fv_s{};
    StagedFieldData field_s{};
    StagedDialogueData dlg_s{};
    std::vector<ChrysmCrystalProp> chrysm_s{};
    std::vector<DragonGeneProp> gene_s{};

    if (!ReadPhaseStates(r, title_s, camp_s, shop_s, battle_s, world_map_s, fairy_s, cutscene_s, ending_s) ||
        !ReadPartyState(r, party_s) || !ReadWorldState(r, world_s) || !ReadBattleState(r, b_s) ||
        !ReadFishingState(r, f_s) || !ReadFairyVillageState(r, fv_s) || !ReadFieldState(r, field_s) ||
        !ReadDialogueState(r, dlg_s) || !ReadProps(r, chrysm_s, gene_s) || r.Remaining() != 0u) {
        return false;
    }

    sim_world::PhaseStack staged_phases(phase_entries[0u].phase, phase_entries[0u].context_id);
    if (phase_entries[0u].flags != 0u) {
        const auto rep = staged_phases.Execute({sim_world::PhaseTransitionOp::Replace, phase_entries[0u].phase,
                                                phase_entries[0u].context_id, phase_entries[0u].flags});
        if (!rep.executed) return false;
    }
    for (usize i = 1u; i < phase_entries.size(); ++i) {
        const auto push = staged_phases.Execute({sim_world::PhaseTransitionOp::Push, phase_entries[i].phase,
                                                 phase_entries[i].context_id, phase_entries[i].flags});
        if (!push.executed) return false;
    }

    m_policy = policy;
    m_tick_count = tick_count;
    m_cut_epoch = cut_epoch;
    m_accumulator_sec = accum_sec;
    m_active_shop_id = active_shop_id;
    m_time_of_day = time_of_day;
    m_interior = interior;
    m_rng.Seed(rng_state);
    m_phases = std::move(staged_phases);
    m_title_state = title_s;
    m_camp_state = camp_s;
    m_shop_state = shop_s;
    m_battle_state = battle_s;
    m_world_map_state = world_map_s;
    m_fairy_village_state = fairy_s;
    m_cutscene_state = cutscene_s;
    m_ending_state = ending_s;
    m_party = std::move(party_s);
    m_world.State() = std::move(world_s);
    m_battle.MutableState() = std::move(b_s);
    m_fishing.MutableState() = std::move(f_s);
    m_fairy_village.MutableState() = std::move(fv_s);

    m_field.BindServices({});
    const i32 sx = field_s.party_members.empty() ? 0 : field_s.party_members[0u].x_fixed;
    const i32 sy = field_s.party_members.empty() ? 0 : field_s.party_members[0u].y_fixed;
    const u8 sf = field_s.party_members.empty() ? 0u : field_s.party_members[0u].facing;
    (void)m_field.LoadArea(field_s.area_id, std::move(field_s.map), sx, sy, sf);
    m_field.SetGameFlags(field_s.game_flags);
    m_field.Camera().State() = field_s.cam;
    m_field.Sequencer().State() = field_s.scenario;
    m_field.PartyMembers() = std::move(field_s.party_members);
    m_field.Actors().Clear();
    for (auto& a : field_s.actors) (void)m_field.Actors().Spawn(std::move(a));

    m_chrysm_props = std::move(chrysm_s);
    m_dragon_gene_props = std::move(gene_s);
    m_pending_field_audio.clear();
    m_pending_fishing_audio.clear();

    SyncSubsystemPolicies();
    RestoreDialogueStepper(m_dialogue, dlg_s);
    RefreshActorSnapshot();
    m_prev_actors = m_curr_actors;
    return true;
}

} // namespace bof3::view
