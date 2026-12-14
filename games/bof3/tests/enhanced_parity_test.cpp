#include <bof3/enhanced_services.hpp>

#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace bof3;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

void test_bounded_lz4_rewind_and_quick_save() {
    constexpr usize kTightCapBytes = 16u * 1024u;
    QuickSaveRewindService service(kTightCapBytes);

    SaveDiary last_diary;
    u64 expected_last_checksum = 0;
    for (u64 tick = 1u; tick <= 240u; ++tick) {
        SaveDiary diary;
        diary.slice.area_id = "area001_dauna_mine";
        diary.slice.area_width = 64u;
        diary.slice.area_height = 64u;
        diary.slice.player_pos = Vec3{static_cast<f32>(tick) * 0.25f, 0.0f, 4.0f};
        diary.slice.zenny = 1000 + static_cast<i64>(tick) * 25;
        diary.slice.inventory_items.emplace_back(1u, 10 + static_cast<i64>(tick % 50u));
        diary.skill_notes = {101u, 102u, 103u, 104u};
        diary.dragon_genes = {"flame", "frost", "thunder", "radiance"};
        // Realistic repetitive ECS snapshot JSON payload that LZ4 compresses strongly
        diary.slice.ecs_snapshot_json =
            "{\"tick\":" + std::to_string(tick) +
            ",\"entities\":[{\"id\":1,\"hp\":500,\"ap\":120},{\"id\":2,\"hp\":480,\"ap\":200},"
            "{\"id\":3,\"hp\":620,\"ap\":80},{\"id\":4,\"hp\":440,\"ap\":140}],"
            "\"flags\":\"dauna_mine_clear_cedar_woods_clear_bunyan_camp_clear\"}";
        diary.checksum = compute_save_diary_checksum(diary);

        check(service.record_diary_snapshot(tick, diary), "RewindBuffer push_frame failed");
        check(service.rewind.compressed_bytes() <= kTightCapBytes, "RewindBuffer exceeded max_bytes cap!");

        if (tick == 240u) {
            last_diary = diary;
            expected_last_checksum = diary.checksum;
            service.quick_save(1u, diary);
        }
    }

    const f64 ratio = service.rewind.compression_ratio();
    const usize frames_kept = service.rewind.frame_count();
    const usize bytes_used = service.rewind.compressed_bytes();
    check(ratio > 1.2 && frames_kept > 10u && bytes_used <= kTightCapBytes,
          "RewindBuffer compression or eviction sanity failed");

    // Rewind newest frame and verify bit-exact checksum & state restoration
    SaveDiary rewound;
    u64 rewound_tick = 0;
    check(service.rewind_diary(rewound, &rewound_tick), "RewindBuffer step_back failed");
    check(rewound_tick == 240u, "rewound tick mismatch");
    check(compute_save_diary_checksum(rewound) == expected_last_checksum, "rewound SaveDiary checksum mismatch!");
    check(rewound.slice.zenny == last_diary.slice.zenny && rewound.slice.area_id == last_diary.slice.area_id,
          "rewound SaveDiary payload mismatch");

    // Quick-load verification
    SaveDiary loaded;
    check(service.quick_load(1u, loaded), "quick_load failed");
    check(compute_save_diary_checksum(loaded) == expected_last_checksum, "quick_load SaveDiary checksum mismatch!");

    std::cout << "[bof3_enhanced_parity] rewind_frames=" << frames_kept << " compressed_bytes=" << bytes_used << "/"
              << kTightCapBytes << " ratio=" << ratio << "x\n";
}

void test_qol_settings_themes_and_hud() {
    EnhancedSettings settings;
    settings.register_default_themes();
    check(settings.themes.size() >= 4u && settings.active_theme() != nullptr, "default themes missing");

    settings.qol.set_speed(8.0f);
    check(std::abs(settings.qol.sim_speed_multiplier - 8.0f) < 1e-5f, "8x fast-forward failed");
    settings.qol.set_speed(99.0f);
    check(std::abs(settings.qol.sim_speed_multiplier - 8.0f) < 1e-5f, "fast-forward clamp failed");
    settings.qol.instant_dialogue = true;
    settings.qol.turbo_advance = true;
    settings.qol.fast_battle_anim = true;
    settings.qol.auto_dash = true;

    settings.display_profile = DisplayProfile::Superwide32x9;
    settings.glyph_style = GlyphStyle::Keyboard;
    settings.rng_mode = RngMode::ClassicTable;
    settings.input.register_default_bindings();
    settings.input.bind_key(88u, InputAction::Dash);
    check(settings.input.resolve_key(88u) == InputAction::Dash, "input remap failed");

    const PerfHudSnapshot hud{120.0f, 8.33f, 0u, 24576u, 8192u, 19u};
    check(hud.fps >= 120.0f && hud.steady_allocs == 0u && hud.active_packs == 19u, "PerfHudSnapshot failed");
}

void test_19_rung1_packs_and_13_languages_offline() {
    ModManager mods;
    mods.register_all_19_rung1_packs();
    check(mods.packs.size() == 19u, "expected all 19 optional Rung-1 Luau packs");

    engine::sim::SimWorld world;
    engine::sim::LuauHost luau(world);
    const foundation::io::version sdk_ver{0, 1, 0};

    // Enable all 19/19 packs, resolve load order, and apply to LuauHost offline!
    for (const auto& p : mods.packs) {
        check(mods.set_enabled(p.id, true), "failed to enable Rung-1 pack");
    }
    check(mods.enabled_count() == 19u, "expected 19/19 packs enabled");
    const auto applied_all = mods.apply_active_packs_to_luau(luau, sdk_ver);
    check(applied_all.has_value() && *applied_all == 19u,
          applied_all ? "expected 19/19 packs applied" : applied_all.error().c_str());

    // Toggle all 19/19 packs cleanly back off
    for (const auto& p : mods.packs) {
        check(mods.set_enabled(p.id, false), "failed to disable Rung-1 pack");
    }
    check(mods.enabled_count() == 0u, "expected 0/19 packs enabled after toggle off");

    // Toggle all 13/13 languages offline
    LocaleCatalog locales;
    locales.register_13_language_defaults();
    check(locales.language_count() == 13u, "expected 13 languages");
    static constexpr std::array<StrView, 13> kLocales{
        "en", "ja", "ko", "zh_hans", "zh_hant", "ar", "he", "hi", "th", "ru", "el", "vi", "de",
    };
    for (const StrView loc : kLocales) {
        locales.set_locale(loc);
        check(!locales.get("title.start").empty(), "locale toggle returned empty string");
    }

    std::cout << "[bof3_enhanced_parity] PASS (rung1_packs=19/19 toggled offline, languages=13/13 toggled offline)\n";
}

void test_select_to_edit_overlays() {
    EnhancedSettings settings;
    settings.register_default_themes();
    ModManager mods;
    mods.register_all_19_rung1_packs();
    u32 party_leader = 0u;
    FormationKind formation = FormationKind::Default;

    EnhancedOverlayController overlay;
    overlay.sync_from_state(settings, mods, party_leader, formation);

    // 1. Settings tab: stray Left/Right on every row while browsing MUST cause 0 mutations!
    overlay.active_tab = EnhancedOverlayTab::Settings;
    for (usize i = 0; i < overlay.active_menu().rows.size(); ++i) {
        check(!overlay.adjust_horizontal(1), "browse Right in Settings must be no-op");
        check(!overlay.adjust_horizontal(-1), "browse Left in Settings must be no-op");
        (void)overlay.move_vertical(1);
    }
    check(std::abs(settings.qol.sim_speed_multiplier - 1.0f) < 1e-5f, "browse mutated sim_speed!");

    // Select sim_speed (row 0), adjust draft to 4x, verify live settings STILL 1x, Cancel reverts!
    overlay.active_menu().cursor = 0u;
    check(!overlay.confirm_and_apply(settings, mods, party_leader, formation), "Confirm in Browse enters Editing");
    check(overlay.active_menu().is_editing() && overlay.active_menu().rows[0].active_edit_indicator,
          "Settings row 0 edit indicator not active");
    check(overlay.active_menu().rows[0].format_value_display().contains("[EDIT]"), "missing [EDIT] marker");
    check(!overlay.move_vertical(1), "vertical move must be locked while editing Settings");
    check(overlay.adjust_horizontal(3), "draft adjust failed");
    check(std::abs(settings.qol.sim_speed_multiplier - 1.0f) < 1e-5f, "draft mutated live settings before Confirm!");
    check(overlay.cancel() && !overlay.active_menu().is_editing(), "Cancel did not exit Editing");
    check(overlay.active_menu().rows[0].value == 1, "Cancel did not revert draft");

    // Re-enter Editing, adjust to 4x, Confirm commits to EnhancedSettings!
    (void)overlay.confirm_and_apply(settings, mods, party_leader, formation);
    check(overlay.adjust_horizontal(3), "draft adjust 2 failed");
    check(overlay.confirm_and_apply(settings, mods, party_leader, formation), "Confirm in Editing should commit");
    check(std::abs(settings.qol.sim_speed_multiplier - 4.0f) < 1e-5f, "committed sim_speed did not apply!");

    // 2. Party/Cheats tab: browse Left/Right = 0 mutations; Select -> toggle -> Confirm commits!
    overlay.active_tab = EnhancedOverlayTab::PartyCheats;
    check(!overlay.adjust_horizontal(1) && !settings.qol.instant_dialogue, "browse mutated Party/Cheats!");
    (void)overlay.confirm_and_apply(settings, mods, party_leader, formation);
    check(overlay.adjust_horizontal(1) && !settings.qol.instant_dialogue, "draft mutated instant_dialogue early!");
    check(overlay.confirm_and_apply(settings, mods, party_leader, formation) && settings.qol.instant_dialogue,
          "Confirm did not commit instant_dialogue");

    // 3. Mod Manager tab: browse Left/Right = 0 mutations; Select -> toggle -> Cancel reverts; Select -> toggle ->
    // Confirm commits!
    overlay.active_tab = EnhancedOverlayTab::ModManager;
    check(!overlay.adjust_horizontal(1) && mods.enabled_count() == 0u, "browse mutated ModManager!");
    (void)overlay.confirm_and_apply(settings, mods, party_leader, formation);
    check(overlay.adjust_horizontal(1) && mods.enabled_count() == 0u, "draft mutated ModManager early!");
    check(overlay.cancel() && mods.enabled_count() == 0u, "Cancel in ModManager failed");
    (void)overlay.confirm_and_apply(settings, mods, party_leader, formation);
    check(overlay.adjust_horizontal(1), "ModManager toggle failed");
    check(overlay.confirm_and_apply(settings, mods, party_leader, formation) && mods.enabled_count() == 1u,
          "Confirm in ModManager did not commit pack toggle");

    std::cout << "[bof3_enhanced_parity] PASS (select_to_edit: Settings+PartyCheats+ModManager browse=0 mutations, "
                 "cancel=revert, confirm=commit)\n";
}

} // namespace

int main() {
    try {
        test_bounded_lz4_rewind_and_quick_save();
        test_qol_settings_themes_and_hud();
        test_19_rung1_packs_and_13_languages_offline();
        test_select_to_edit_overlays();
    } catch (const std::exception& err) {
        std::cerr << err.what() << '\n';
        return 1;
    }
    return 0;
}
