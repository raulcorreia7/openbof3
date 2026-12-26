// [bof3:save-game] JSON serialization codecs for BOF3 SaveGame.
#include <bof3/systems/save/world_snapshot.hpp>
#include <engine/core/json/json.hpp>

#include <algorithm>
#include <array>

namespace bof3::save {
namespace {

using core::json::Value;
using core::json::Writer;

constexpr usize kInitialPayloadReserve = 4096u;

// --- JSON serialization helpers ---

template <typename T> void WriteUIntArray(Writer& w, StrView key, const std::vector<T>& vec) {
    w.Key(key).BeginArray();
    for (const T v : vec) w.value(static_cast<u64>(v));
    w.EndArray();
}

template <typename T, usize N> void WriteUIntFixed(Writer& w, StrView key, const std::array<T, N>& arr) {
    w.Key(key).BeginArray();
    for (const T v : arr) w.value(static_cast<u64>(v));
    w.EndArray();
}

void WriteFlagsJson(Writer& w, const FlagBank& f) {
    w.Key("flags").BeginObject();
    w.Key("scenario_rows").BeginArray();
    for (const auto& row : f.scenario_rows) {
        w.BeginArray();
        for (const u8 v : row) w.value(static_cast<u32>(v));
        w.EndArray();
    }
    w.EndArray();
    WriteUIntFixed(w, "event_flags", f.event_flags);
    WriteUIntFixed(w, "chest_flags", f.chest_flags);
    WriteUIntFixed(w, "search_spot_flags", f.search_spot_flags);
    WriteUIntFixed(w, "encountered_enemies", f.encountered_enemies);
    WriteUIntFixed(w, "identified_enemies", f.identified_enemies);
    WriteUIntFixed(w, "learned_abilities", f.learned_abilities);
    w.Key("found_genes").value(f.found_genes);
    WriteUIntArray(w, "masters_met", f.masters_met);
    WriteUIntArray(w, "masters_apprenticed", f.masters_apprenticed);
    w.Key("extended_flags_size").value(static_cast<u64>(f.extended_flags.size()));
    w.Key("extended_flags_set").BeginArray();
    for (const usize bit : f.extended_flags) w.value(static_cast<u64>(bit));
    w.EndArray();
    w.EndObject();
}

void WritePartyJson(Writer& w, const std::vector<PartyMember>& party) {
    w.Key("party").BeginArray();
    for (const auto& m : party) {
        w.BeginObject();
        w.Key("character_id").value(m.character_id);
        w.Key("name").value(m.name);
        w.Key("age_stage").value(static_cast<u32>(m.age_stage));
        w.Key("joined").value(m.joined);
        w.Key("active").value(m.active);
        w.Key("is_leader").value(m.is_leader);
        w.Key("level").value(m.level);
        w.Key("exp").value(m.exp);
        w.Key("hp").value(m.hp);
        w.Key("max_hp").value(m.max_hp);
        w.Key("ap").value(m.ap);
        w.Key("max_ap").value(m.max_ap);
        w.Key("power").value(m.power);
        w.Key("defense").value(m.defense);
        w.Key("agility").value(m.agility);
        w.Key("intelligence").value(m.intelligence);
        w.Key("willpower").value(m.willpower);
        w.Key("status_mask").value(m.status_mask);
        w.Key("fatigue").value(m.fatigue);
        w.Key("master_id").value(static_cast<u32>(m.master_id));
        w.Key("master_level").value(static_cast<u32>(m.master_level));
        WriteUIntArray(w, "equip_slots", m.equip_slots);
        WriteUIntArray(w, "learned_abilities", m.learned_abilities);
        WriteUIntArray(w, "learned_enemy_skills", m.learned_enemy_skills);
        WriteUIntArray(w, "spliced_genes", m.spliced_genes);
        w.Key("dragon_transformed").value(m.dragon_transformed);
        w.Key("dragon_form_id").value(static_cast<u32>(m.dragon_form_id));
        w.EndObject();
    }
    w.EndArray();
}

void WriteFieldJson(Writer& w, const FieldState& f) {
    w.Key("field").BeginObject();
    w.Key("area_id").value(static_cast<u32>(f.area_id));
    w.Key("area_slug").value(f.area_slug);
    w.Key("player_x_fixed").value(f.player_x_fixed);
    w.Key("player_y_fixed").value(f.player_y_fixed);
    w.Key("player_z_fixed").value(f.player_z_fixed);
    w.Key("player_facing").value(static_cast<u32>(f.player_facing));
    w.Key("camera_yaw_deg").value(f.camera_yaw_deg);
    w.Key("camera_angle_12bit").value(static_cast<u32>(f.camera_angle_12bit));
    w.Key("encounter_gauge").value(f.encounter_gauge);
    w.Key("step_counter").value(f.step_counter);
    w.Key("return_area_id").value(static_cast<u32>(f.return_area_id));
    w.Key("return_x_fixed").value(f.return_x_fixed);
    w.Key("return_y_fixed").value(f.return_y_fixed);
    w.Key("return_pending").value(static_cast<u32>(f.return_pending));
    w.Key("actors").BeginArray();
    for (const auto& a : f.actors) {
        w.BeginObject()
            .Key("actor_id")
            .value(static_cast<u32>(a.actor_id))
            .Key("x_fixed")
            .value(a.x_fixed)
            .Key("y_fixed")
            .value(a.y_fixed)
            .Key("z_fixed")
            .value(a.z_fixed)
            .Key("facing")
            .value(static_cast<u32>(a.facing))
            .Key("anim_id")
            .value(static_cast<u32>(a.anim_id))
            .Key("state")
            .value(static_cast<u32>(a.state))
            .Key("visible")
            .value(a.visible)
            .EndObject();
    }
    w.EndArray().EndObject();
}

void WriteBattleAndVmJson(Writer& w, const BattleState& b, const ScriptVmState& vm) {
    w.Key("battle").BeginObject();
    w.Key("in_battle").value(b.in_battle);
    w.Key("encounter_id").value(static_cast<u32>(b.encounter_id));
    w.Key("turn_number").value(b.turn_number);
    w.Key("phase").value(static_cast<u32>(b.phase));
    w.Key("active_actor_index").value(static_cast<u32>(b.active_actor_index));
    w.Key("command_cursor").value(static_cast<u32>(b.command_cursor));
    w.Key("target_cursor").value(static_cast<u32>(b.target_cursor));
    w.Key("pending_exp").value(b.pending_exp);
    w.Key("pending_zenny").value(b.pending_zenny);
    WriteUIntArray(w, "pending_drops", b.pending_drops);
    WriteUIntArray(w, "turn_queue", b.turn_queue);
    w.Key("enemies").BeginArray();
    for (const auto& e : b.enemies) {
        w.BeginObject()
            .Key("enemy_id")
            .value(static_cast<u32>(e.enemy_id))
            .Key("name")
            .value(e.name)
            .Key("hp")
            .value(e.hp)
            .Key("max_hp")
            .value(e.max_hp)
            .Key("ap")
            .value(e.ap)
            .Key("max_ap")
            .value(e.max_ap)
            .Key("status_mask")
            .value(e.status_mask)
            .Key("ai_phase")
            .value(static_cast<u32>(e.ai_phase))
            .Key("alive")
            .value(e.alive)
            .EndObject();
    }
    w.EndArray().EndObject();

    w.Key("vm").BeginObject();
    w.Key("scenario_id").value(static_cast<u32>(vm.scenario_id));
    w.Key("scene_step").value(static_cast<u32>(vm.scene_step));
    w.Key("scene_substep").value(static_cast<u32>(vm.scene_substep));
    w.Key("scene_event_timer").value(static_cast<u32>(vm.scene_event_timer));
    w.Key("script_vars").BeginArray();
    for (const i32 sv : vm.script_vars) w.value(sv);
    w.EndArray();
    w.Key("vm_pc").value(vm.vm_pc);
    w.Key("vm_wait_ticks").value(vm.vm_wait_ticks);
    WriteUIntArray(w, "vm_call_stack", vm.vm_call_stack);
    w.Key("active_dialogue_id").value(vm.active_dialogue_id);
    w.Key("active_dialogue_cursor").value(vm.active_dialogue_cursor);
    w.EndObject();
}

// --- JSON deserialization helpers ---

template <typename T> void ReadUInt(const Value& obj, StrView key, T& out) noexcept {
    if (const auto* v = obj.find(key)) {
        if (const auto u = v->AsU64()) out = static_cast<T>(*u);
    }
}

template <typename T> void ReadInt(const Value& obj, StrView key, T& out) noexcept {
    if (const auto* v = obj.find(key)) {
        if (const auto i = v->AsI64()) out = static_cast<T>(*i);
    }
}

void ReadBool(const Value& obj, StrView key, bool& out) noexcept {
    if (const auto* v = obj.find(key)) {
        if (const auto b = v->AsBool()) out = *b;
    }
}

void ReadStr(const Value& obj, StrView key, Str& out) {
    if (const auto* v = obj.find(key)) {
        if (const auto s = v->AsString()) out = Str{*s};
    }
}

template <typename T> void ReadUIntVec(const Value& obj, StrView key, std::vector<T>& out) {
    out.clear();
    const auto* v = obj.find(key);
    const auto* arr = v ? v->AsArray() : nullptr;
    if (!arr) return;
    out.reserve(arr->size());
    for (const auto& elem : *arr) {
        if (const auto u = elem.AsU64()) out.push_back(static_cast<T>(*u));
    }
}

template <typename T, usize N> void ReadUIntFixed(const Value& obj, StrView key, std::array<T, N>& out) noexcept {
    const auto* v = obj.find(key);
    const auto* arr = v ? v->AsArray() : nullptr;
    if (!arr) return;
    const usize count = std::min(N, arr->size());
    for (usize i = 0u; i < count; ++i) {
        if (const auto u = (*arr)[i].AsU64()) out[i] = static_cast<T>(*u);
    }
}

void ReadFlagsJson(const Value& root, FlagBank& f) {
    const auto* obj = root.find("flags");
    if (!obj || !obj->IsObject()) return;
    if (const auto* rows = obj->find("scenario_rows"); rows && rows->AsArray()) {
        const auto& arr = *rows->AsArray();
        const usize rcount = std::min(f.scenario_rows.size(), arr.size());
        for (usize r = 0u; r < rcount; ++r) {
            if (const auto* row_arr = arr[r].AsArray()) {
                const usize ccount = std::min(f.scenario_rows[r].size(), row_arr->size());
                for (usize c = 0u; c < ccount; ++c) {
                    if (const auto u = (*row_arr)[c].AsU64()) f.scenario_rows[r][c] = static_cast<u8>(*u);
                }
            }
        }
    }
    ReadUIntFixed(*obj, "event_flags", f.event_flags);
    ReadUIntFixed(*obj, "chest_flags", f.chest_flags);
    ReadUIntFixed(*obj, "search_spot_flags", f.search_spot_flags);
    ReadUIntFixed(*obj, "encountered_enemies", f.encountered_enemies);
    ReadUIntFixed(*obj, "identified_enemies", f.identified_enemies);
    ReadUIntFixed(*obj, "learned_abilities", f.learned_abilities);
    ReadUInt(*obj, "found_genes", f.found_genes);
    ReadUIntVec(*obj, "masters_met", f.masters_met);
    ReadUIntVec(*obj, "masters_apprenticed", f.masters_apprenticed);
    u64 ext_size = 0u;
    ReadUInt(*obj, "extended_flags_size", ext_size);
    f.extended_flags.clear();
    f.extended_flags.resize(static_cast<usize>(ext_size), false);
    if (const auto* set_v = obj->find("extended_flags_set"); set_v && set_v->AsArray()) {
        for (const auto& elem : *set_v->AsArray()) {
            if (const auto bit = elem.AsU64(); bit && *bit < f.extended_flags.size()) {
                f.extended_flags.Set(static_cast<usize>(*bit), true);
            }
        }
    }
}

void ReadPartyJson(const Value& root, std::vector<PartyMember>& party) {
    party.clear();
    const auto* arr_v = root.find("party");
    const auto* arr = arr_v ? arr_v->AsArray() : nullptr;
    if (!arr) return;
    party.reserve(arr->size());
    for (const auto& mv : *arr) {
        if (!mv.IsObject()) continue;
        PartyMember m{};
        ReadUInt(mv, "character_id", m.character_id);
        ReadStr(mv, "name", m.name);
        ReadUInt(mv, "age_stage", m.age_stage);
        ReadBool(mv, "joined", m.joined);
        ReadBool(mv, "active", m.active);
        ReadBool(mv, "is_leader", m.is_leader);
        ReadUInt(mv, "level", m.level);
        ReadUInt(mv, "exp", m.exp);
        ReadInt(mv, "hp", m.hp);
        ReadInt(mv, "max_hp", m.max_hp);
        ReadInt(mv, "ap", m.ap);
        ReadInt(mv, "max_ap", m.max_ap);
        ReadInt(mv, "power", m.power);
        ReadInt(mv, "defense", m.defense);
        ReadInt(mv, "agility", m.agility);
        ReadInt(mv, "intelligence", m.intelligence);
        ReadInt(mv, "willpower", m.willpower);
        ReadUInt(mv, "status_mask", m.status_mask);
        ReadInt(mv, "fatigue", m.fatigue);
        ReadUInt(mv, "master_id", m.master_id);
        ReadUInt(mv, "master_level", m.master_level);
        ReadUIntVec(mv, "equip_slots", m.equip_slots);
        ReadUIntVec(mv, "learned_abilities", m.learned_abilities);
        ReadUIntVec(mv, "learned_enemy_skills", m.learned_enemy_skills);
        ReadUIntVec(mv, "spliced_genes", m.spliced_genes);
        ReadBool(mv, "dragon_transformed", m.dragon_transformed);
        ReadUInt(mv, "dragon_form_id", m.dragon_form_id);
        party.push_back(std::move(m));
    }
}

void ReadFieldJson(const Value& root, FieldState& f) {
    const auto* obj = root.find("field");
    if (!obj || !obj->IsObject()) return;
    ReadUInt(*obj, "area_id", f.area_id);
    ReadStr(*obj, "area_slug", f.area_slug);
    ReadInt(*obj, "player_x_fixed", f.player_x_fixed);
    ReadInt(*obj, "player_y_fixed", f.player_y_fixed);
    ReadInt(*obj, "player_z_fixed", f.player_z_fixed);
    ReadUInt(*obj, "player_facing", f.player_facing);
    if (const auto* yaw = obj->find("camera_yaw_deg"); yaw && yaw->AsF64()) {
        f.camera_yaw_deg = static_cast<f32>(*yaw->AsF64());
    }
    ReadUInt(*obj, "camera_angle_12bit", f.camera_angle_12bit);
    ReadUInt(*obj, "encounter_gauge", f.encounter_gauge);
    ReadUInt(*obj, "step_counter", f.step_counter);
    ReadUInt(*obj, "return_area_id", f.return_area_id);
    ReadInt(*obj, "return_x_fixed", f.return_x_fixed);
    ReadInt(*obj, "return_y_fixed", f.return_y_fixed);
    ReadUInt(*obj, "return_pending", f.return_pending);
    f.actors.clear();
    if (const auto* actors = obj->find("actors"); actors && actors->AsArray()) {
        for (const auto& av : *actors->AsArray()) {
            if (!av.IsObject()) continue;
            FieldActor a{};
            ReadUInt(av, "actor_id", a.actor_id);
            ReadInt(av, "x_fixed", a.x_fixed);
            ReadInt(av, "y_fixed", a.y_fixed);
            ReadInt(av, "z_fixed", a.z_fixed);
            ReadUInt(av, "facing", a.facing);
            ReadUInt(av, "anim_id", a.anim_id);
            ReadUInt(av, "state", a.state);
            ReadBool(av, "visible", a.visible);
            f.actors.push_back(a);
        }
    }
}

void ReadBattleAndVmJson(const Value& root, BattleState& b, ScriptVmState& vm) {
    if (const auto* obj = root.find("battle"); obj && obj->IsObject()) {
        ReadBool(*obj, "in_battle", b.in_battle);
        ReadUInt(*obj, "encounter_id", b.encounter_id);
        ReadUInt(*obj, "turn_number", b.turn_number);
        ReadUInt(*obj, "phase", b.phase);
        ReadUInt(*obj, "active_actor_index", b.active_actor_index);
        ReadUInt(*obj, "command_cursor", b.command_cursor);
        ReadUInt(*obj, "target_cursor", b.target_cursor);
        ReadUInt(*obj, "pending_exp", b.pending_exp);
        ReadUInt(*obj, "pending_zenny", b.pending_zenny);
        ReadUIntVec(*obj, "pending_drops", b.pending_drops);
        ReadUIntVec(*obj, "turn_queue", b.turn_queue);
        b.enemies.clear();
        if (const auto* enemies = obj->find("enemies"); enemies && enemies->AsArray()) {
            for (const auto& ev : *enemies->AsArray()) {
                if (!ev.IsObject()) continue;
                BattleEnemy e{};
                ReadUInt(ev, "enemy_id", e.enemy_id);
                ReadStr(ev, "name", e.name);
                ReadInt(ev, "hp", e.hp);
                ReadInt(ev, "max_hp", e.max_hp);
                ReadInt(ev, "ap", e.ap);
                ReadInt(ev, "max_ap", e.max_ap);
                ReadUInt(ev, "status_mask", e.status_mask);
                ReadUInt(ev, "ai_phase", e.ai_phase);
                ReadBool(ev, "alive", e.alive);
                b.enemies.push_back(std::move(e));
            }
        }
    }
    if (const auto* vmo = root.find("vm"); vmo && vmo->IsObject()) {
        ReadUInt(*vmo, "scenario_id", vm.scenario_id);
        ReadUInt(*vmo, "scene_step", vm.scene_step);
        ReadUInt(*vmo, "scene_substep", vm.scene_substep);
        ReadUInt(*vmo, "scene_event_timer", vm.scene_event_timer);
        if (const auto* sv = vmo->find("script_vars"); sv && sv->AsArray()) {
            const auto& arr = *sv->AsArray();
            const usize count = std::min(vm.script_vars.size(), arr.size());
            for (usize i = 0u; i < count; ++i) {
                if (const auto val = arr[i].AsI64()) vm.script_vars[i] = static_cast<i32>(*val);
            }
        }
        ReadUInt(*vmo, "vm_pc", vm.vm_pc);
        ReadUInt(*vmo, "vm_wait_ticks", vm.vm_wait_ticks);
        ReadUIntVec(*vmo, "vm_call_stack", vm.vm_call_stack);
        ReadUInt(*vmo, "active_dialogue_id", vm.active_dialogue_id);
        ReadUInt(*vmo, "active_dialogue_cursor", vm.active_dialogue_cursor);
    }
}

void ReadMetaAndInventoryJson(const Value& root, SaveGame& game) {
    ReadUInt(root, "game_mode", game.game_mode);
    ReadUInt(root, "return_mode", game.return_mode);
    ReadStr(root, "hero_name", game.hero_name);
    ReadUInt(root, "tick_count", game.tick_count);
    ReadUInt(root, "save_count", game.save_count);
    if (const auto* clk = root.find("play_clock"); clk && clk->IsObject()) {
        ReadUInt(*clk, "hours", game.play_clock.hours);
        ReadUInt(*clk, "minutes", game.play_clock.minutes);
        ReadUInt(*clk, "seconds", game.play_clock.seconds);
        ReadUInt(*clk, "thirtieths", game.play_clock.thirtieths);
    }
    if (const auto* rng = root.find("rng"); rng && rng->IsObject()) {
        ReadUInt(*rng, "retail_seed", game.rng.retail_seed);
        ReadUInt(*rng, "sideband_seed", game.rng.sideband_seed);
        ReadUInt(*rng, "rng_mode", game.rng.rng_mode);
    }
    if (const auto* cfg = root.find("config"); cfg && cfg->IsObject()) {
        ReadInt(*cfg, "message_speed", game.config.message_speed);
        ReadUInt(*cfg, "window_style", game.config.window_style);
        ReadUInt(*cfg, "window_clut", game.config.window_clut);
        ReadBool(*cfg, "mono_sound", game.config.mono_sound);
        ReadBool(*cfg, "autorun", game.config.autorun);
        ReadUInt(*cfg, "controller_preset", game.config.controller_preset);
        ReadBool(*cfg, "widescreen", game.config.widescreen);
        ReadUInt(*cfg, "ui_backend", game.config.ui_backend);
    }
    if (const auto* prog = root.find("progression"); prog && prog->IsObject()) {
        ReadUInt(*prog, "chapter", game.progression.chapter);
        ReadUInt(*prog, "battle_count", game.progression.battle_count);
        ReadUInt(*prog, "total_zenny_earned", game.progression.total_zenny_earned);
        ReadUInt(*prog, "chests_opened", game.progression.chests_opened);
        ReadUInt(*prog, "search_spots_found", game.progression.search_spots_found);
        ReadUInt(*prog, "fishing_sessions", game.progression.fishing_sessions);
        ReadUInt(*prog, "fishing_rank", game.progression.fishing_rank);
        ReadUInt(*prog, "master_battle_streak", game.progression.master_battle_streak);
        ReadInt(*prog, "fairy_count", game.progression.fairy_count);
        ReadUInt(*prog, "fairy_culture", game.progression.fairy_culture);
        ReadUInt(*prog, "fairy_job_progress", game.progression.fairy_job_progress);
        ReadUInt(*prog, "desert_clock", game.progression.desert.clock);
        ReadUInt(*prog, "desert_days", game.progression.desert.days);
        ReadUInt(*prog, "desert_reserve", game.progression.desert.reserve);
    }
    if (const auto* inv = root.find("inventory"); inv && inv->IsObject()) {
        ReadInt(*inv, "zenny", game.inventory.zenny);
        game.inventory.stacks.clear();
        if (const auto* stacks = inv->find("stacks"); stacks && stacks->AsArray()) {
            for (const auto& sv : *stacks->AsArray()) {
                if (!sv.IsObject()) continue;
                ItemStack st{};
                ReadUInt(sv, "item_id", st.item_id);
                ReadUInt(sv, "category", st.category);
                ReadInt(sv, "quantity", st.quantity);
                game.inventory.stacks.push_back(st);
            }
        }
        ReadUIntVec(*inv, "vital_items", game.inventory.vital_items);
        ReadUIntVec(*inv, "ability_stock", game.inventory.ability_stock);
    }
}

} // namespace

namespace {

void WriteProgressionAndInventoryJson(Writer& w, const Progression& p, const Inventory& inv) {
    w.Key("progression")
        .BeginObject()
        .Key("chapter")
        .value(p.chapter)
        .Key("battle_count")
        .value(p.battle_count)
        .Key("total_zenny_earned")
        .value(p.total_zenny_earned)
        .Key("chests_opened")
        .value(p.chests_opened)
        .Key("search_spots_found")
        .value(p.search_spots_found)
        .Key("fishing_sessions")
        .value(p.fishing_sessions)
        .Key("fishing_rank")
        .value(static_cast<u32>(p.fishing_rank))
        .Key("master_battle_streak")
        .value(static_cast<u32>(p.master_battle_streak))
        .Key("fairy_count")
        .value(static_cast<i32>(p.fairy_count))
        .Key("fairy_culture")
        .value(static_cast<u32>(p.fairy_culture))
        .Key("fairy_job_progress")
        .value(static_cast<u32>(p.fairy_job_progress))
        .Key("desert_clock")
        .value(static_cast<u32>(p.desert.clock))
        .Key("desert_days")
        .value(static_cast<u32>(p.desert.days))
        .Key("desert_reserve")
        .value(static_cast<u32>(p.desert.reserve))
        .EndObject();

    w.Key("inventory").BeginObject().Key("zenny").value(inv.zenny).Key("stacks").BeginArray();
    for (const auto& st : inv.stacks) {
        w.BeginObject()
            .Key("item_id")
            .value(static_cast<u32>(st.item_id))
            .Key("category")
            .value(static_cast<u32>(st.category))
            .Key("quantity")
            .value(st.quantity)
            .EndObject();
    }
    w.EndArray();
    WriteUIntArray(w, "vital_items", inv.vital_items);
    WriteUIntArray(w, "ability_stock", inv.ability_stock);
    w.EndObject();
}

} // namespace

Str ToJSON(const SaveGame& game) {
    Writer w(kInitialPayloadReserve);
    w.BeginObject();
    w.Key("format").value("bof3_save_json");
    w.Key("version").value(kWorldSnapshotVersion);
    w.Key("game_mode").value(static_cast<u32>(game.game_mode));
    w.Key("return_mode").value(static_cast<u32>(game.return_mode));
    w.Key("hero_name").value(game.hero_name);
    w.Key("tick_count").value(game.tick_count);
    w.Key("save_count").value(game.save_count);

    w.Key("play_clock")
        .BeginObject()
        .Key("hours")
        .value(static_cast<u32>(game.play_clock.hours))
        .Key("minutes")
        .value(static_cast<u32>(game.play_clock.minutes))
        .Key("seconds")
        .value(static_cast<u32>(game.play_clock.seconds))
        .Key("thirtieths")
        .value(static_cast<u32>(game.play_clock.thirtieths))
        .EndObject();

    w.Key("rng")
        .BeginObject()
        .Key("retail_seed")
        .value(game.rng.retail_seed)
        .Key("sideband_seed")
        .value(game.rng.sideband_seed)
        .Key("rng_mode")
        .value(static_cast<u32>(game.rng.rng_mode))
        .EndObject();

    w.Key("config")
        .BeginObject()
        .Key("message_speed")
        .value(static_cast<i32>(game.config.message_speed))
        .Key("window_style")
        .value(static_cast<u32>(game.config.window_style))
        .Key("window_clut")
        .value(static_cast<u32>(game.config.window_clut))
        .Key("mono_sound")
        .value(game.config.mono_sound)
        .Key("autorun")
        .value(game.config.autorun)
        .Key("controller_preset")
        .value(static_cast<u32>(game.config.controller_preset))
        .Key("widescreen")
        .value(game.config.widescreen)
        .Key("ui_backend")
        .value(static_cast<u32>(game.config.ui_backend))
        .EndObject();

    WriteFlagsJson(w, game.flags);
    WritePartyJson(w, game.party);
    WriteProgressionAndInventoryJson(w, game.progression, game.inventory);
    WriteFieldJson(w, game.field);
    WriteBattleAndVmJson(w, game.battle, game.vm);
    w.EndObject();
    return w.Take();
}

Expected<SaveGame, SaveError> FromJSON(StrView json_text) {
    auto parsed = core::json::ParseText(json_text);
    if (!parsed || !parsed->IsObject()) return std::unexpected(SaveError::Malformed);
    const Value& root = *parsed;
    SaveGame game{};
    ReadMetaAndInventoryJson(root, game);
    ReadFlagsJson(root, game.flags);
    ReadPartyJson(root, game.party);
    ReadFieldJson(root, game.field);
    ReadBattleAndVmJson(root, game.battle, game.vm);
    return game;
}

} // namespace bof3::save
