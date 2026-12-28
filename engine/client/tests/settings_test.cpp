#include <engine/client/settings/registry.hpp>

#include <array>
#include <doctest/doctest.h>
#include <vector>

namespace {

using namespace client::settings;

TEST_CASE("settings_test: schema_registration_and_duplicate_empty_rejection") {
    SettingsRegistry registry;
    CHECK(registry.RegisteredSpecs().empty());

    SettingSpec empty_spec{};
    empty_spec.kind = SettingKind::Bool;
    CHECK_FALSE(registry.RegisterSpec(empty_spec));
    CHECK(registry.RegisteredSpecs().empty());

    SettingSpec flag_spec{};
    flag_spec.id = "custom.flag";
    flag_spec.kind = SettingKind::Bool;
    flag_spec.default_value = false;

    REQUIRE(registry.RegisterSpec(flag_spec));
    const SettingSpec* registered = registry.Find("custom.flag");
    REQUIRE(registered != nullptr);
    CHECK(registered->id == "custom.flag");
    CHECK(registry.RegisteredSpecs().size() == 1u);

    // Duplicate ID must be rejected without modifying the registry.
    CHECK_FALSE(registry.RegisterSpec(flag_spec));
    CHECK(registry.RegisteredSpecs().size() == 1u);

    const std::array<SettingSpec, 3u> batch = {{
        SettingSpec{.id = "", .kind = SettingKind::Bool},
        SettingSpec{.id = "custom.flag", .kind = SettingKind::Bool},
        SettingSpec{.id = "custom.second", .kind = SettingKind::Bool},
    }};
    registry.RegisterSchema(batch);
    CHECK(registry.RegisteredSpecs().size() == 2u);
    CHECK(registry.Find("custom.second") != nullptr);
}

TEST_CASE("settings_test: prefix_subscriptions_and_unsubscribe") {
    SettingsRegistry registry = SettingsRegistry::WithBuiltins();

    std::vector<Str> video_events;
    std::vector<Str> exact_events;
    std::vector<Str> all_events;

    const u64 video_tok = registry.Subscribe("video.", [&](StrView id) { video_events.emplace_back(id); });
    const u64 exact_tok = registry.Subscribe("video.hdr_mode", [&](StrView id) { exact_events.emplace_back(id); });
    const u64 all_tok = registry.Subscribe("", [&](StrView id) { all_events.emplace_back(id); });
    CHECK(video_tok != 0u);
    CHECK(exact_tok != 0u);
    CHECK(all_tok != 0u);
    CHECK(registry.Subscribe("video.", SettingChangedCallback{}) == 0u);

    ClientSettings s{};
    Str err;
    REQUIRE(registry.Apply(s, "video.hdr_mode=2", &err));
    CHECK(s.video.hdr_mode == static_cast<i32>(HdrMode::On));
    CHECK(video_events.size() == 1u);
    CHECK(video_events[0] == "video.hdr_mode");
    CHECK(exact_events.size() == 1u);
    CHECK(all_events.size() == 1u);

    REQUIRE(registry.Apply(s, "audio.volume=0.5", &err));
    CHECK(s.audio.volume == doctest::Approx(0.5f));
    CHECK(video_events.size() == 1u);
    CHECK(exact_events.size() == 1u);
    CHECK(all_events.size() == 2u);

    registry.Unsubscribe(video_tok);
    REQUIRE(registry.Apply(s, "video.bloom=strong", &err));
    CHECK(s.video.bloom == 3);
    CHECK(video_events.size() == 1u);
    CHECK(all_events.size() == 3u);

    registry.Unsubscribe(exact_tok);
    registry.Unsubscribe(all_tok);
}

TEST_CASE("settings_test: apply_assignments_and_default_registry") {
    ISettingsRegistry& reg = DefaultSettingsRegistry();
    REQUIRE(reg.Find("video.hdr_mode") != nullptr);
    REQUIRE(reg.Find("assist.currency_multiplier") != nullptr);

    ClientSettings s{};
    Str err;
    REQUIRE(reg.Apply(s, "video.hdr_mode=2", &err));
    CHECK(s.video.hdr_mode == static_cast<i32>(HdrMode::On));

    REQUIRE(reg.Apply(s, "video.tonemap_mode = agx", &err));
    CHECK(s.video.tonemap_mode == static_cast<i32>(TonemapMode::Agx));

    REQUIRE(reg.Apply(s, "video.diorama_details = true", &err));
    CHECK(s.video.diorama_details);

    REQUIRE(reg.Apply(s, "assist.party_change_anywhere = 2", &err));
    CHECK(s.assist.party_change_anywhere == 2);

    // Invalid syntax and unknown keys fail cleanly.
    CHECK_FALSE(reg.Apply(s, "video.hdr_mode", &err));
    CHECK(!err.empty());
    CHECK_FALSE(reg.Apply(s, "video.nonexistent=1", &err));
    CHECK(!err.empty());
    CHECK_FALSE(reg.Apply(s, "video.hdr_mode=not_a_mode", &err));
    CHECK(!err.empty());
}

TEST_CASE("settings_test: toml_round_trip") {
    ClientSettings original{};
    original.video.internal_res = kInternalRes4x;
    original.video.widescreen_mode = static_cast<i32>(WidescreenMode::Aspect21x9);
    original.video.hdr_mode = static_cast<i32>(HdrMode::On);
    original.video.hdr_peak_nits = 1400;
    original.video.tonemap_mode = static_cast<i32>(TonemapMode::PbrNeutral);
    original.video.post_aa_mode = static_cast<i32>(PostAaMode::Smaa);
    original.video.radiance_cascades = 3;
    original.video.diorama_details = true;
    original.video.reduced_motion = true;
    original.video.soft_shadows = 2;
    original.video.bloom = 2;
    original.video.ambient_occlusion = 4;
    original.video.day_night_cycle = 5;
    original.video.weather = 3;
    original.video.color_grade = 4;
    original.video.vsync_mode = kVsyncOff;
    original.video.frame_limit = 120;
    original.video.decoupled_render = false;
    original.video.motion_interpolation = static_cast<i32>(MotionInterpolationMode::Ultra);
    original.video.glow_colors = {0x112233, 0x445566, -1, -1};

    original.audio.volume = 0.75f;
    original.audio.music_volume = 0.5f;
    original.audio.sfx_volume = 0.85f;
    original.audio.audio_stereo_width = 1.25f;
    original.audio.audio_device = "Studio Output";

    original.gameplay.fast_forward_speed = 8u;
    original.gameplay.rewind_enabled = true;
    original.gameplay.rewind_memory_mb = 128;
    original.gameplay.message_speed = 4;
    original.gameplay.auto_save_area = true;
    original.gameplay.rng_mode = static_cast<i32>(RngMode::Smooth);
    original.gameplay.radial_slots = {"save", "load", "menu", "pause", "rewind", "fast_forward"};

    original.ui.flash_reduction = true;
    original.ui.metrics_hud_mode = kMetricsHudDetailed;
    original.ui.hud_opacity = 80;
    original.ui.ui_scale_percent = 125;

    original.mods.achievements_enabled = true;
    original.mods.update_check_automatically = false;
    original.mods.update_channel = "beta";
    original.mods.allow_native_mods = true;
    original.mods.mod_catalog_urls = {"https://example.invalid/catalog.toml"};

    original.assist.currency_multiplier = 3;
    original.assist.drop_rate_multiplier = 2;
    original.assist.post_battle_recovery = 2;
    original.assist.field_step_regen = 1;
    original.assist.party_change_anywhere = 1;
    original.assist.level_lock = 50;

    original.debug.log_level = "debug";
    original.debug.developer_mode = true;

    const Str serialized = SerializeSettingsToml(original);
    REQUIRE(!serialized.empty());

    ClientSettings restored{};
    Str err;
    REQUIRE_MESSAGE(ParseSettingsToml(serialized, restored, &err), err);
    CHECK(restored == original);
}

TEST_CASE("settings_test: retired_legacy_video_keys_rejected") {
    const Span<const StrView> retired = RetiredVideoKeys();
    REQUIRE(retired.size() == 14u);

    ISettingsRegistry& reg = DefaultSettingsRegistry();
    for (const StrView key : retired) {
        CHECK(IsRetiredSettingKey(key));

        ClientSettings parsed{};
        Str err;
        const Str toml_doc = "[video]\n" + Str{key} + " = 1\n";
        CHECK_FALSE(ParseSettingsToml(toml_doc, parsed, &err));
        CHECK(!err.empty());

        err.clear();
        const Str assign = "video." + Str{key} + "=1";
        CHECK_FALSE(reg.Apply(parsed, assign, &err));
        CHECK(!err.empty());
    }
}

TEST_CASE("settings_test: strict_bounds_clamping") {
    constexpr StrView kOutOfBoundsToml = R"toml(
schema_version = 1

[video]
internal_res = 99
hdr_peak_nits = 99999
hdr_paper_white_nits = 5
frame_limit = 5000
cas_sharpness = -42
glow_colors = [99999999, -50]

[audio]
volume = 4.5
music_volume = -1.25
audio_stereo_width = 9.0

[gameplay]
rewind_memory_mb = 999999
message_speed = 500
touch_scale = 10

[ui]
hud_opacity = 250
ui_scale_percent = 999

[assist]
currency_multiplier = 99
fast_run_speed = 10
enemy_level_offset = -999
max_level = 999
)toml";

    ClientSettings s{};
    Str err;
    REQUIRE_MESSAGE(ParseSettingsToml(kOutOfBoundsToml, s, &err), err);

    CHECK(s.video.internal_res == kMaxInternalResSetting);
    CHECK(s.video.hdr_peak_nits == kMaxHdrPeakNits);
    CHECK(s.video.hdr_paper_white_nits == kMinHdrPaperWhiteNits);
    CHECK(s.video.frame_limit == kMaxExplicitFrameLimitFps);
    CHECK(s.video.cas_sharpness == 0);
    CHECK(s.video.glow_colors[0] == kMaxRgb24);
    CHECK(s.video.glow_colors[1] == 0);

    CHECK(s.audio.volume == doctest::Approx(kMaxAudioVolume));
    CHECK(s.audio.music_volume == doctest::Approx(kMinAudioVolume));
    CHECK(s.audio.audio_stereo_width == doctest::Approx(kMaxStereoWidth));

    CHECK(s.gameplay.rewind_memory_mb == kMaxRewindMemoryMb);
    CHECK(s.gameplay.message_speed == kMaxMessageSpeed);
    CHECK(s.gameplay.touch_scale == kMinTouchScale);

    CHECK(s.ui.hud_opacity == kMaxHudOpacity);
    CHECK(s.ui.ui_scale_percent == kMaxUiScalePercent);

    CHECK(s.assist.currency_multiplier == kMaxAssistMultiplier);
    CHECK(s.assist.fast_run_speed == kMinFastRunSpeedPercent);
    CHECK(s.assist.enemy_level_offset == kMinLevelOffset);
    CHECK(s.assist.max_level == kUnlockedMaxLevel);

    // Apply() also clamps out-of-range scalar values cleanly.
    ISettingsRegistry& reg = DefaultSettingsRegistry();
    REQUIRE(reg.Apply(s, "ui.ui_scale_percent=10", &err));
    CHECK(s.ui.ui_scale_percent == kMinUiScalePercent);
    REQUIRE(reg.Apply(s, "audio.volume=-5.0", &err));
    CHECK(s.audio.volume == doctest::Approx(kMinAudioVolume));
    REQUIRE(reg.Apply(s, "video.frame_limit=-99", &err));
    CHECK(s.video.frame_limit == kFrameLimitUnlimited);
}

TEST_CASE("settings_test: owning dynamic specs, generation teardown, and unknown TOML key preservation") {
    SettingsRegistry registry = SettingsRegistry::WithBuiltins();
    const usize builtin_count = registry.RegisteredSpecs().size();

    // Register dynamic spec from temporary scope-local strings & choice vectors (zero dangling pointers).
    {
        SettingSpec mod_spec{};
        mod_spec.id = Str{"mod_alpha.preset"};
        mod_spec.kind = SettingKind::Choice;
        mod_spec.label = Str{"Mod Preset"};
        mod_spec.choices = {
            SettingChoice{Str{"normal"}, Str{"Normal"}, 0},
            SettingChoice{Str{"turbo"}, Str{"Turbo"}, 1},
        };
        mod_spec.default_value = i32{0};
        REQUIRE(registry.RegisterOwnedSpec(std::move(mod_spec), 7u, 1u));

        SettingSpec legacy_mod_spec{};
        legacy_mod_spec.id = Str{"mod_alpha.legacy_only"};
        legacy_mod_spec.kind = SettingKind::Bool;
        legacy_mod_spec.default_value = true;
        REQUIRE(registry.RegisterOwnedSpec(std::move(legacy_mod_spec), 7u, 1u));
    }

    // Gen 2 hot-reload upgrades mod_alpha.preset in-place and adds a new key.
    {
        SettingSpec upgraded{};
        upgraded.id = "mod_alpha.preset";
        upgraded.kind = SettingKind::Choice;
        upgraded.choices = {
            SettingChoice{"normal", "Normal", 0},
            SettingChoice{"turbo", "Turbo", 1},
            SettingChoice{"extreme", "Extreme", 2},
        };
        upgraded.default_value = i32{0};
        REQUIRE(registry.RegisterOwnedSpec(std::move(upgraded), 7u, 2u));
    }

    // Retiring gen 1 removes only gen-1-only specs and leaves gen-2 replacement + builtins intact.
    CHECK(registry.RemoveByOwner(7u, 1u) == 1u);
    CHECK(registry.Find("mod_alpha.legacy_only") == nullptr);
    const SettingSpec* active = registry.Find("mod_alpha.preset");
    REQUIRE(active != nullptr);
    CHECK(active->generation == 2u);
    CHECK(active->choices.size() == 3u);
    CHECK(registry.RegisteredSpecs().size() == builtin_count + 1u);

    ClientSettings s{};
    Str err;
    REQUIRE_MESSAGE(registry.Apply(s, "mod_alpha.preset = extreme", &err), err);
    CHECK(ReadSettingInt(*active, s) == 2);

    // Unknown TOML keys in both known and unknown sections must be preserved across load/save round-trips.
    constexpr StrView kTomlWithUnknowns = R"toml(
schema_version = 1

[video]
fullscreen = false
future_flag = true

[mod_alpha]
preset = "turbo"

[unloaded_mod]
difficulty = 3
ratio = 1.75
title = "Hardcore"
tags = ["challenge", "ironman"]
)toml";

    ClientSettings parsed{};
    REQUIRE_MESSAGE(ParseSettingsToml(kTomlWithUnknowns, registry, parsed, &err), err);
    CHECK_FALSE(parsed.video.fullscreen);
    CHECK(ReadSettingInt(*active, parsed) == 1);
    REQUIRE(parsed.preserved_unknown_toml.size() == 5u);

    const Str serialized = SerializeSettingsToml(parsed, registry);
    ClientSettings roundtripped{};
    REQUIRE_MESSAGE(ParseSettingsToml(serialized, registry, roundtripped, &err), err);
    CHECK(roundtripped == parsed);
    CHECK(ReadSettingInt(*active, roundtripped) == 1);

    // Retiring gen 2 removes the remaining mod spec; builtins remain intact.
    CHECK(registry.RemoveByOwner(7u, 2u) == 1u);
    CHECK(registry.Find("mod_alpha.preset") == nullptr);
    CHECK(registry.RegisteredSpecs().size() == builtin_count);
}

} // namespace
