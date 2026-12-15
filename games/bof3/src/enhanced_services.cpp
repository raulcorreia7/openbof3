#include <bof3/enhanced_services.hpp>

#include <algorithm>
#include <array>
#include <string>

namespace bof3 {

// --- QolConfig & EnhancedSettings ---

void QolConfig::set_speed(f32 multiplier) noexcept {
    sim_speed_multiplier = std::clamp(multiplier, 1.0f, 8.0f);
}

void EnhancedSettings::register_default_themes() {
    themes.clear();
    themes.push_back(OverlayTheme{"theme.classic_blue"_id, "Classic Blue", 0x3A86FFFFu, 0x0E1B3AE8u, 0.90f});
    themes.push_back(OverlayTheme{"theme.dragon_amber"_id, "Dragon Amber", 0xFF9F1Cu, 0x26170AE8u, 0.88f});
    themes.push_back(OverlayTheme{"theme.high_contrast"_id, "High Contrast", 0xFFFFFFFFu, 0x000000F5u, 0.96f});
    themes.push_back(OverlayTheme{"theme.slate_minimal"_id, "Slate Minimal", 0x94A3B8FFu, 0x1E293BD8u, 0.84f});
}

const OverlayTheme* EnhancedSettings::active_theme() const noexcept {
    const auto it = std::ranges::find_if(themes, [this](const OverlayTheme& t) { return t.id == active_theme_id; });
    return it == themes.end() ? nullptr : &(*it);
}

// --- SaveDiary Serialization & QuickSaveRewindService ---

QuickSaveRewindService::QuickSaveRewindService(usize max_rewind_bytes) noexcept : rewind(max_rewind_bytes) {}

bool QuickSaveRewindService::record_diary_snapshot(u64 tick, const SaveDiary& diary) {
    const std::vector<byte> raw = serialize_save_diary_bytes(diary);
    return rewind.push_frame(tick, raw);
}

bool QuickSaveRewindService::rewind_diary(SaveDiary& out_diary, u64* out_tick) {
    std::vector<byte> raw;
    if (!rewind.step_back(raw, out_tick)) return false;
    auto parsed = deserialize_save_diary_bytes(raw);
    if (!parsed.has_value()) return false;
    out_diary = std::move(*parsed);
    return true;
}

void QuickSaveRewindService::quick_save(u32 slot, const SaveDiary& diary) {
    quick_slots[slot] = serialize_save_diary_bytes(diary);
}

bool QuickSaveRewindService::quick_load(u32 slot, SaveDiary& out_diary) const {
    const auto it = quick_slots.find(slot);
    if (it == quick_slots.end()) return false;
    auto parsed = deserialize_save_diary_bytes(it->second);
    if (!parsed.has_value()) return false;
    out_diary = std::move(*parsed);
    return true;
}

// --- ModManager & All 19 Optional Rung-1 Luau Packs ---

void ModManager::register_all_19_rung1_packs() {
    packs.clear();
    static constexpr std::array<std::pair<StrView, StrView>, 19> kPacks{{
        {"vanilla_caps", "Classic PS1 Vanilla Caps"},
        {"encounter_half", "Half Random Encounters"},
        {"encounter_zero", "Disable Random Encounters"},
        {"exp_2x", "2x Experience Gain"},
        {"zenny_2x", "2x Zenny Gain"},
        {"fast_text", "Instant Dialogue Text"},
        {"auto_dash", "Always Dash on Field"},
        {"skill_preview", "Examine Skill Preview"},
        {"boss_hp_bar", "Boss HP & Phase Bar"},
        {"hard_mode", "Veteran Hard Mode"},
        {"master_no_penalty", "Zero Master Stat Penalties"},
        {"gene_quickstart", "Early Dragon Gene Unlock"},
        {"fishing_assist", "Relaxed Fishing Tension"},
        {"fairy_fast_build", "2x Fairy Village Construction"},
        {"desert_compass", "Desert True North Compass"},
        {"shop_discount", "Merchant Guild 20% Discount"},
        {"crt_overlay", "CRT Scanline Presentation"},
        {"hd_fonts", "Crisp MSDF HD Fonts"},
        {"classic_sfx", "Classic SPU SFX Balance"},
    }};
    packs.reserve(kPacks.size());
    for (const auto& [id, title] : kPacks) {
        const Str toml = "[pack]\nid = \"" + Str(id) + "\"\nname = \"" + Str(title) +
                         "\"\nversion = \"1.0.0\"\nsdk_api_version = \"0.1.0\"\nkind = \"mod\"\n";
        const auto parsed = openbof3::sdk::parse_pack_manifest(toml);
        Rung1PackEntry entry;
        entry.id = Str(id);
        entry.title = Str(title);
        entry.luau_source = "local pack_id = '" + Str(id) + "'\nreturn pack_id\n";
        entry.enabled = false;
        if (parsed.has_value()) {
            entry.manifest = *parsed;
        }
        packs.push_back(std::move(entry));
    }
}

bool ModManager::set_enabled(StrView pack_id, bool enabled) {
    for (Rung1PackEntry& p : packs) {
        if (p.id == pack_id) {
            p.enabled = enabled;
            return true;
        }
    }
    return false;
}

usize ModManager::enabled_count() const noexcept {
    return static_cast<usize>(std::ranges::count_if(packs, [](const Rung1PackEntry& p) { return p.enabled; }));
}

Expected<openbof3::sdk::PackPlan, openbof3::sdk::PackProblem>
ModManager::resolve_active_plan(foundation::io::version sdk_ver) const {
    std::vector<openbof3::sdk::PackManifest> active;
    for (const Rung1PackEntry& p : packs) {
        if (p.enabled) active.push_back(p.manifest);
    }
    return openbof3::sdk::resolve_pack_load_order(active, sdk_ver);
}

Expected<usize, Str> ModManager::apply_active_packs_to_luau(engine::sim::LuauHost& luau,
                                                            foundation::io::version sdk_ver) const {
    const auto plan = resolve_active_plan(sdk_ver);
    if (!plan.has_value()) {
        return std::unexpected(plan.error().detail);
    }
    usize applied = 0;
    for (const auto& manifest : plan->order) {
        const auto it = std::ranges::find_if(packs, [&](const Rung1PackEntry& p) { return p.id == manifest.id; });
        if (it == packs.end()) continue;
        const auto res = luau.eval_mod_chunk(it->id, it->id + ".luau", it->luau_source);
        if (!res.has_value()) {
            return std::unexpected(res.error().message);
        }
        ++applied;
    }
    return applied;
}

// --- Explicit Select-to-Edit Overlay Controller ---

void EnhancedOverlayController::sync_from_state(const EnhancedSettings& settings, const ModManager& mods,
                                                u32 active_party_leader, FormationKind formation) {
    using openbof3::sdk::MenuOptionRow;
    settings_menu = {};
    settings_menu.rows.push_back(
        MenuOptionRow{"set.sim_speed"_id, "Sim Speed (1x-8x)", static_cast<i32>(settings.qol.sim_speed_multiplier), 1,
                      8, 1, static_cast<i32>(settings.qol.sim_speed_multiplier), false, true, false});
    settings_menu.rows.push_back(MenuOptionRow{"set.display"_id, "Display Profile",
                                               static_cast<i32>(settings.display_profile), 0, 5, 1,
                                               static_cast<i32>(settings.display_profile), true, true, false});
    settings_menu.rows.push_back(MenuOptionRow{"set.glyphs"_id, "Glyph Style", static_cast<i32>(settings.glyph_style),
                                               0, 3, 1, static_cast<i32>(settings.glyph_style), true, true, false});
    settings_menu.rows.push_back(MenuOptionRow{"set.master_vol"_id, "Master Volume",
                                               static_cast<i32>(settings.audio.master * 100.0f), 0, 100, 10,
                                               static_cast<i32>(settings.audio.master * 100.0f), false, true, false});
    settings_menu.rows.push_back(MenuOptionRow{"set.rng_mode"_id, "RNG Mode", static_cast<i32>(settings.rng_mode), 0, 2,
                                               1, static_cast<i32>(settings.rng_mode), true, true, false});

    party_cheats_menu = {};
    party_cheats_menu.rows.push_back(MenuOptionRow{"cheat.instant_text"_id, "Instant Dialogue",
                                                   settings.qol.instant_dialogue ? 1 : 0, 0, 1, 1,
                                                   settings.qol.instant_dialogue ? 1 : 0, true, true, false});
    party_cheats_menu.rows.push_back(MenuOptionRow{"cheat.turbo"_id, "Turbo Advance",
                                                   settings.qol.turbo_advance ? 1 : 0, 0, 1, 1,
                                                   settings.qol.turbo_advance ? 1 : 0, true, true, false});
    party_cheats_menu.rows.push_back(MenuOptionRow{"cheat.auto_dash"_id, "Auto Dash", settings.qol.auto_dash ? 1 : 0, 0,
                                                   1, 1, settings.qol.auto_dash ? 1 : 0, true, true, false});
    party_cheats_menu.rows.push_back(MenuOptionRow{"party.leader"_id, "Party Leader Slot",
                                                   static_cast<i32>(active_party_leader), 0, 15, 1,
                                                   static_cast<i32>(active_party_leader), false, true, false});
    party_cheats_menu.rows.push_back(MenuOptionRow{"party.formation"_id, "Battle Formation",
                                                   static_cast<i32>(formation), 0, 4, 1, static_cast<i32>(formation),
                                                   true, true, false});

    mod_manager_menu = {};
    mod_manager_menu.rows.reserve(mods.packs.size());
    for (const Rung1PackEntry& pack : mods.packs) {
        const i32 on = pack.enabled ? 1 : 0;
        mod_manager_menu.rows.push_back(MenuOptionRow{StrId{pack.id}, pack.title, on, 0, 1, 1, on, true, true, false});
    }
}

openbof3::sdk::SelectToEditController& EnhancedOverlayController::active_menu() noexcept {
    switch (active_tab) {
    case EnhancedOverlayTab::Settings:
        return settings_menu;
    case EnhancedOverlayTab::PartyCheats:
        return party_cheats_menu;
    case EnhancedOverlayTab::ModManager:
        return mod_manager_menu;
    }
    return settings_menu;
}

const openbof3::sdk::SelectToEditController& EnhancedOverlayController::active_menu() const noexcept {
    switch (active_tab) {
    case EnhancedOverlayTab::Settings:
        return settings_menu;
    case EnhancedOverlayTab::PartyCheats:
        return party_cheats_menu;
    case EnhancedOverlayTab::ModManager:
        return mod_manager_menu;
    }
    return settings_menu;
}

bool EnhancedOverlayController::move_vertical(i32 delta) noexcept {
    return active_menu().move_vertical(delta);
}

bool EnhancedOverlayController::adjust_horizontal(i32 delta) noexcept {
    return active_menu().adjust_horizontal(delta);
}

bool EnhancedOverlayController::confirm_and_apply(EnhancedSettings& settings, ModManager& mods,
                                                  u32& active_party_leader, FormationKind& formation) {
    const auto committed = active_menu().confirm();
    if (!committed.has_value()) return false;

    if (active_tab == EnhancedOverlayTab::ModManager) {
        const auto pack =
            std::ranges::find(mods.packs, committed->row_id, [](const auto& entry) { return StrId{entry.id}; });
        if (pack == mods.packs.end()) return false;
        pack->enabled = committed->new_value != 0;
        return true;
    }

    struct State {
        EnhancedSettings& options;
        u32& leader;
        FormationKind& formation;
    };
    struct Binding {
        StrId id;
        void (*apply)(State, i32);
    };
    static constexpr auto bindings = std::to_array<Binding>({
        {"set.sim_speed"_id, [](State s, i32 v) { s.options.qol.set_speed(static_cast<f32>(v)); }},
        {"set.display"_id, [](State s, i32 v) { s.options.display_profile = static_cast<DisplayProfile>(v); }},
        {"set.glyphs"_id, [](State s, i32 v) { s.options.glyph_style = static_cast<GlyphStyle>(v); }},
        {"set.master_vol"_id, [](State s, i32 v) { s.options.audio.master = static_cast<f32>(v) / 100.0f; }},
        {"set.rng_mode"_id, [](State s, i32 v) { s.options.rng_mode = static_cast<RngMode>(v); }},
        {"cheat.instant_text"_id, [](State s, i32 v) { s.options.qol.instant_dialogue = v != 0; }},
        {"cheat.turbo"_id, [](State s, i32 v) { s.options.qol.turbo_advance = v != 0; }},
        {"cheat.auto_dash"_id, [](State s, i32 v) { s.options.qol.auto_dash = v != 0; }},
        {"party.leader"_id, [](State s, i32 v) { s.leader = static_cast<u32>(std::max(v, 0)); }},
        {"party.formation"_id, [](State s, i32 v) { s.formation = static_cast<FormationKind>(v); }},
    });
    const auto* const binding = std::ranges::find(bindings, committed->row_id, &Binding::id);
    if (binding == bindings.end()) return false;
    binding->apply({settings, active_party_leader, formation}, committed->new_value);
    return true;
}

bool EnhancedOverlayController::cancel() noexcept {
    return active_menu().cancel();
}

} // namespace bof3
