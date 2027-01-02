#pragma once

// Domain-sliced client settings structs composed into ClientSettings.
// Pure data and bounds constants; zero platform, I/O, or singleton state.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <array>
#include <variant>
#include <vector>

namespace client::settings {

using core::f32;
using core::f64;
using core::i32;
using core::i64;
using core::Str;
using core::StrView;
using core::u32;
using core::u64;
using core::u8;
using core::usize;

inline constexpr i32 kSettingsSchemaVersion = 1;

// Video bounds and defaults.
inline constexpr u32 kAutoInternalRes = 0u;
inline constexpr u32 kInternalRes1x = 1u;
inline constexpr u32 kInternalRes2x = 2u;
inline constexpr u32 kInternalRes4x = 4u;
inline constexpr u32 kMaxInternalResSetting = 8u;
inline constexpr u32 kDefaultInternalRes = kAutoInternalRes;
inline constexpr u32 kMaxWindowDimension = 16384u;

inline constexpr i32 kFrameLimitFollowVsync = 0;
inline constexpr i32 kFrameLimitAdaptive = -1;
inline constexpr i32 kFrameLimitUnlimited = -2;
inline constexpr i32 kMinExplicitFrameLimitFps = 15;
inline constexpr i32 kMaxExplicitFrameLimitFps = 1000;

inline constexpr i32 kVsyncOff = 0;
inline constexpr i32 kVsyncOn = 1;
inline constexpr i32 kVsyncAuto = 2;

inline constexpr i32 kDefaultPixelArtSmoothing = 2;
inline constexpr i32 kMaxPixelArtSmoothing = 3;
inline constexpr i32 kDefaultOcclusionReveal = 1;
inline constexpr i32 kMaxOcclusionReveal = 7;
inline constexpr i32 kDefaultOcclusionRevealStrength = 70;
inline constexpr i32 kDefaultOcclusionRevealSoftness = 50;
inline constexpr i32 kMaxOcclusionRevealPct = 100;
inline constexpr i32 kDefaultTextureScale = 2;
inline constexpr i32 kMaxTextureScale = 4;
inline constexpr i32 kDefaultTexturePolicy = 1;
inline constexpr i32 kMaxTexturePolicy = 3;
inline constexpr i32 kDefaultAaMode = 1;
inline constexpr i32 kMaxAaMode = 3;
inline constexpr i32 kDefaultDitherMode = 2;
inline constexpr i32 kMaxDitherMode = 3;
inline constexpr i32 kMaxPresentShader = 8;
inline constexpr i32 kMaxTex3dFilter = 4;
inline constexpr i32 kMaxDisplayEffect = 8;

inline constexpr i32 kDefaultHdrPeakNits = 1000;
inline constexpr i32 kMinHdrPeakNits = 100;
inline constexpr i32 kMaxHdrPeakNits = 10000;
inline constexpr i32 kDefaultHdrPaperWhiteNits = 200;
inline constexpr i32 kMinHdrPaperWhiteNits = 80;
inline constexpr i32 kMaxHdrPaperWhiteNits = 1000;
inline constexpr i32 kMaxCasSharpness = 100;
inline constexpr i32 kMaxQualityTier = 4;
inline constexpr i32 kMaxEffectTier = 3;
inline constexpr i32 kMinLightIntensity = 25;
inline constexpr i32 kMaxLightIntensity = 300;
inline constexpr i32 kDefaultLightIntensity = 65;
inline constexpr i32 kMinLightReach = 25;
inline constexpr i32 kMaxLightReach = 250;
inline constexpr i32 kDefaultLightReach = 80;
inline constexpr i32 kMinShadowStrength = 0;
inline constexpr i32 kMaxShadowStrength = 250;
inline constexpr i32 kDefaultShadowStrength = 55;
inline constexpr i32 kMinBaseLight = 50;
inline constexpr i32 kMaxBaseLight = 100;
inline constexpr i32 kDefaultBaseLight = 100;
inline constexpr i32 kMaxLightPercent = 100;
inline constexpr i32 kMaxLookPreset = 5;
inline constexpr i32 kMaxScenePreset = 5;
inline constexpr i32 kMaxClockMode = 10;
inline constexpr i32 kMaxWeatherMode = 11;
inline constexpr i32 kMaxColorGradeMode = 8;
inline constexpr usize kGlowColorCount = 4u;
inline constexpr i32 kMaxRgb24 = 0xFFFFFF;

enum class AspectMode : i32 {
    Fit = 0,
    FitCrt = 1,
    Stretch = 2,
    Integer = 3,
    Fill = 4,
};

enum class WidescreenMode : i32 {
    Off = 0,
    Auto = 1,
    Aspect16x10 = 2,
    Aspect16x9 = 3,
    Aspect21x9 = 4,
    Aspect32x9 = 5,
};

enum class HdrMode : i32 {
    Off = 0,
    Auto = 1,
    On = 2,
};

enum class TonemapMode : i32 {
    None = 0,
    Reinhard = 1,
    Aces = 2,
    Agx = 3,
    PbrNeutral = 4,
};

enum class PostAaMode : i32 {
    None = 0,
    Fxaa = 1,
    Cmaa2 = 2,
    Smaa = 3,
};

enum class MotionInterpolationMode : i32 {
    Off = 0,
    Standard = 1,
    Smooth = 2,
    Ultra = 3,
};

struct VideoSettings {
    u32 internal_res = kDefaultInternalRes;
    u32 window_width = 0u;
    u32 window_height = 0u;
    bool fullscreen = true;
    i32 aspect_mode = static_cast<i32>(AspectMode::Fit);
    i32 widescreen_mode = static_cast<i32>(WidescreenMode::Auto);
    bool linear_filter = false;
    i32 present_shader = 0;
    i32 tex_3d_filter = 0;
    i32 pixel_art_smoothing = kDefaultPixelArtSmoothing;
    i32 occlusion_reveal = kDefaultOcclusionReveal;
    i32 occlusion_reveal_strength = kDefaultOcclusionRevealStrength;
    i32 occlusion_reveal_softness = kDefaultOcclusionRevealSoftness;
    i32 texture_scale = kDefaultTextureScale;
    i32 texture_policy = kDefaultTexturePolicy;
    i32 aa_mode = kDefaultAaMode;
    i32 dither_mode = kDefaultDitherMode;
    bool color_24bit = true;
    bool chroma_smooth = true;
    i32 hdr_mode = static_cast<i32>(HdrMode::Off);
    i32 hdr_peak_nits = kDefaultHdrPeakNits;
    i32 hdr_paper_white_nits = kDefaultHdrPaperWhiteNits;
    i32 tonemap_mode = static_cast<i32>(TonemapMode::None);
    i32 post_aa_mode = static_cast<i32>(PostAaMode::Cmaa2);
    [[nodiscard]] bool FxaaEnabled() const noexcept { return post_aa_mode == static_cast<i32>(PostAaMode::Fxaa); }
    i32 display_effect = 0;
    i32 cas_sharpness = 0;
    i32 radiance_cascades = 0;
    bool radiance_all_lighting = false;
    bool diorama_details = false;
    bool reduced_motion = false;
    i32 soft_shadows = 0;
    i32 light_intensity = kDefaultLightIntensity;
    i32 light_reach = kDefaultLightReach;
    i32 shadow_strength = kDefaultShadowStrength;
    i32 base_light = kDefaultBaseLight;
    bool modern_lighting = false;
    bool modern_shadows = false;
    bool hide_painted_shadows = false;
    bool wide_boss_framing = false;
    i32 look_preset = 0;
    i32 scene_preset = 0;
    i32 ambient_occlusion = 0;
    i32 rim_lighting = 0;
    i32 bloom = 0;
    i32 contact_shadows = 0;
    i32 pbr_micro_relief = 0;
    i32 pbr_shading = 0;
    i32 ambient_particles = 0;
    bool area_atmospheres = false;
    i32 water_effects = 0;
    i32 day_night_cycle = 0;
    i32 weather = 0;
    i32 color_grade = 0;
    i32 depth_fog = 0;
    i32 scene_detail = 0;
    i32 surface_sheen = 0;
    i32 depth_of_field = 0;
    i32 battle_modern_fx = 0;
    i32 combat_particles = 0;
    i32 spell_impact_fx = 0;
    i32 spell_particles = 0;
    i32 status_aura_fx = 0;
    i32 experimental_pbr_mode = 0;
    i32 experimental_shadow_mode = 0;
    i32 experimental_spell_aura_mode = 0;
    std::array<i32, kGlowColorCount> glow_colors = {-1, -1, -1, -1};
    i32 vsync_mode = kVsyncAuto;
    i32 frame_limit = kFrameLimitFollowVsync;
    bool decoupled_render = true;
    bool precise_geometry = true;
    bool camera_lock = true;
    i32 motion_interpolation = static_cast<i32>(MotionInterpolationMode::Smooth);

    [[nodiscard]] constexpr bool operator==(const VideoSettings&) const noexcept = default;
};

// Audio bounds and defaults.
inline constexpr f32 kMinAudioVolume = 0.0f;
inline constexpr f32 kMaxAudioVolume = 1.0f;
inline constexpr f32 kMinStereoWidth = 0.0f;
inline constexpr f32 kMaxStereoWidth = 1.5f;
inline constexpr i32 kDefaultAudioLatencyMode = 1;
inline constexpr i32 kMaxAudioLatencyMode = 2;
inline constexpr i32 kMaxAudioCharacter = 2;
inline constexpr i32 kMaxVoiceInterpolation = 2;
inline constexpr i32 kMaxMixQuality = 1;

struct AudioSettings {
    f32 volume = kMaxAudioVolume;
    f32 music_volume = kMaxAudioVolume;
    f32 sfx_volume = kMaxAudioVolume;
    i32 audio_latency_mode = kDefaultAudioLatencyMode;
    bool audio_low_pass = false;
    i32 audio_character = 0;
    i32 audio_voice_interpolation = 0;
    i32 audio_mix_quality = 0;
    f32 audio_stereo_width = 1.0f;
    bool muted = false;
    bool mute_output = false;
    bool mute_on_focus_loss = false;
    bool pause_on_focus_loss = true;
    Str audio_device{};

    [[nodiscard]] bool operator==(const AudioSettings&) const noexcept = default;
};

// Gameplay bounds and defaults.
inline constexpr u32 kUncappedFastForwardSpeed = 0u;
inline constexpr u32 kDefaultFastForwardSpeed = 4u;
inline constexpr u32 kMinFastForwardSpeed = 1u;
inline constexpr u32 kMaxFastForwardSpeed = 100u;
inline constexpr i32 kFastForwardAudioTimeStretch = 0;
inline constexpr i32 kFastForwardAudioPitchShift = 1;
inline constexpr i32 kFastForwardAudioMute = 2;
inline constexpr i32 kDefaultRewindMemoryMb = 32;
inline constexpr i32 kMinRewindMemoryMb = 0;
inline constexpr i32 kMaxRewindMemoryMb = 4096;
inline constexpr i32 kInstantMessageSpeed = 0;
inline constexpr i32 kDefaultMessageSpeed = 1;
inline constexpr i32 kMaxMessageSpeed = 64;
inline constexpr i32 kMinCrashBackupMinutes = 0;
inline constexpr i32 kMaxCrashBackupMinutes = 1440;
inline constexpr i32 kMaxGlyphStyle = 3;
inline constexpr i32 kMaxVibrationStrength = 100;
inline constexpr i32 kMaxScreenShake = 100;
inline constexpr i32 kDefaultTouchOpacity = 65;
inline constexpr i32 kMaxTouchOpacity = 100;
inline constexpr i32 kDefaultTouchScale = 100;
inline constexpr i32 kMinTouchScale = 50;
inline constexpr i32 kMaxTouchScale = 200;
inline constexpr i32 kDefaultTouchLayout = 1;
inline constexpr i32 kMaxTouchLayout = 2;
inline constexpr i32 kMaxTouchStickMode = 1;
inline constexpr i32 kMaxOpeningMovieTier = 4;
inline constexpr usize kRadialSlotCount = 6u;

enum class RngMode : i32 {
    Classic = 0,
    Smooth = 1,
    Lucky = 2,
    Deterministic = 3,
};

struct GameplaySettings {
    u32 fast_forward_speed = kDefaultFastForwardSpeed;
    bool fast_forward_toggle = false;
    bool battle_fast_forward = false;
    i32 fast_forward_audio = kFastForwardAudioTimeStretch;
    bool rewind_enabled = false;
    i32 rewind_memory_mb = kDefaultRewindMemoryMb;
    i32 glyph_style = 0;
    i32 vibration_strength = 0;
    bool vibration_combat = true;
    bool vibration_field = true;
    bool vibration_ui = true;
    i32 screen_shake = 0;
    bool feedback_audio_ducking = false;
    bool turbo_confirm = false;
    i32 touch_opacity = kDefaultTouchOpacity;
    i32 touch_scale = kDefaultTouchScale;
    i32 touch_layout = kDefaultTouchLayout;
    i32 touch_stick_mode = 0;
    bool touch_haptics = true;
    bool touch_auto_dim = true;
    bool classic_controls = false;
    bool swap_confirm_cancel = false;
    bool input_display = false;
    bool info_panel = false;
    bool suspend_on_quit = false;
    bool auto_save_area = false;
    bool skip_logo = false;
    i32 opening_movie_tier = 0;
    bool title_settings_shortcut = true;
    i32 crash_backup_minutes = 0;
    bool fast_load = false;
    bool loading_turbo = false;
    bool asset_cache = true;
    bool async_texture_decode = true;
    bool async_rewind = true;
    i32 message_speed = kDefaultMessageSpeed;
    bool quick_title = true;
    i32 rng_mode = static_cast<i32>(RngMode::Classic);
    bool intro_fade = false;
    Str save_slot1 = "slot1.sav";
    Str save_slot2 = "slot2.sav";
    std::array<Str, kRadialSlotCount> radial_slots = {
        "save", "load", "rewind", "fast_forward", "fast_story", "menu",
    };

    [[nodiscard]] bool operator==(const GameplaySettings&) const noexcept = default;
};

// UI overlay bounds and defaults.
inline constexpr i32 kDefaultHudOpacity = 45;
inline constexpr i32 kMinHudOpacity = 0;
inline constexpr i32 kMaxHudOpacity = 100;
inline constexpr i32 kMetricsHudOff = 0;
inline constexpr i32 kMetricsHudSimple = 1;
inline constexpr i32 kMetricsHudDetailed = 2;
inline constexpr i32 kDefaultUiScalePercent = 100;
inline constexpr i32 kMinUiScalePercent = 75;
inline constexpr i32 kMaxUiScalePercent = 200;
inline constexpr i32 kUiScaleStepPercent = 5;
inline constexpr i32 kMinUiFontScale = 75;
inline constexpr i32 kMaxUiFontScale = 200;
inline constexpr i32 kDefaultUiFontScale = 100;
inline constexpr i32 kMinUiAxisScale = 50;
inline constexpr i32 kMaxUiAxisScale = 200;
inline constexpr i32 kDefaultUiAxisScale = 100;
inline constexpr i32 kMaxHudCorner = 3;
inline constexpr i32 kMaxUiFont = 3;

enum class MenuBackend : i32 { Auto, Classic, Modern };

struct UiSettings {
    i32 menu_backend = static_cast<i32>(MenuBackend::Auto);
    bool neutral_theme = false;
    bool high_contrast = false;
    bool safe_clamp_16x9 = false;
    bool flash_reduction = false;
    i32 metrics_hud_mode = kMetricsHudOff;
    i32 hud_opacity = kDefaultHudOpacity;
    i32 hud_corner = 0;
    i32 ui_font = 0;
    i32 ui_scale_percent = kDefaultUiScalePercent;
    i32 ui_font_scale = kDefaultUiFontScale;
    i32 ui_scale_x = kDefaultUiAxisScale;
    i32 ui_scale_y = kDefaultUiAxisScale;

    [[nodiscard]] constexpr bool operator==(const UiSettings&) const noexcept = default;
};

// Mod, updater, and achievement bounds and defaults.
inline constexpr i32 kDefaultUpdatePromptTimeoutSeconds = 10;
inline constexpr i32 kMaxUpdatePromptTimeoutSeconds = 3600;
inline constexpr i32 kMaxUpdateCheckFrequencyHours = 720;

struct ModSettings {
    bool achievements_enabled = false;
    bool achievements_hardcore = false;
    bool achievements_notifications = true;
    Str achievements_username{};
    bool update_check_automatically = true;
    Str update_skip_version{};
    Str update_channel = "stable";
    Str update_target = "auto";
    Str update_repository{};
    Str update_feed_url{};
    Str update_download_base{};
    bool update_allow_custom_source = false;
    bool update_prompt_enabled = true;
    bool update_auto_apply = false;
    bool update_show_changelog = true;
    i32 update_prompt_timeout_seconds = kDefaultUpdatePromptTimeoutSeconds;
    i32 update_check_frequency_hours = 0;
    bool content_enabled = true;
    bool content_auto_update = false;
    bool content_allow_custom_source = false;
    Str content_manifest_url{};
    Str content_manifest_file{};
    bool allow_native_mods = false;
    std::vector<Str> mod_catalog_urls{};

    [[nodiscard]] bool operator==(const ModSettings&) const noexcept = default;
};

// Assist multipliers, scaling, recovery, and progression tuning bounds and defaults.
inline constexpr i32 kMinAssistMultiplier = 0;
inline constexpr i32 kMaxAssistMultiplier = 10;
inline constexpr i32 kMinFastRunSpeedPercent = 50;
inline constexpr i32 kMaxFastRunSpeedPercent = 300;
inline constexpr i32 kDefaultFastRunSpeedPercent = 150;
inline constexpr i32 kMinLevelingSpeedPercent = 0;
inline constexpr i32 kMaxLevelingSpeedPercent = 500;
inline constexpr i32 kDefaultLevelingSpeedPercent = 100;
inline constexpr i32 kMinEncounterRatePercent = 0;
inline constexpr i32 kMaxEncounterRatePercent = 400;
inline constexpr i32 kDefaultEncounterRatePercent = 100;
inline constexpr i32 kMinBenchExpPercent = 0;
inline constexpr i32 kMaxBenchExpPercent = 200;
inline constexpr i32 kMinRatePercent = 0;
inline constexpr i32 kMaxRatePercent = 500;
inline constexpr i32 kDefaultRatePercent = 100;
inline constexpr i32 kMaxRateMode = 3;
inline constexpr i32 kMinCombatScalingPercent = -200;
inline constexpr i32 kMaxCombatScalingPercent = 300;
inline constexpr i32 kMinApCostPercent = 0;
inline constexpr i32 kMaxApCostPercent = 300;
inline constexpr i32 kDefaultApCostPercent = 100;
inline constexpr i32 kMinShopPricePercent = 10;
inline constexpr i32 kMaxShopPricePercent = 300;
inline constexpr i32 kDefaultShopPricePercent = 100;
inline constexpr i32 kMinLevelOffset = -50;
inline constexpr i32 kMaxLevelOffset = 50;
inline constexpr i32 kMinMaxLevel = 1;
inline constexpr i32 kDefaultMaxLevel = 99;
inline constexpr i32 kUnlockedMaxLevel = 255;
inline constexpr i32 kMaxWorldTier = 20;
inline constexpr i32 kMaxScalingCurve = 4;
inline constexpr i32 kMaxEnemyPackScaling = 4;
inline constexpr i32 kMaxBossScalingMode = 2;
inline constexpr i32 kMaxDifficultyMode = 2;
inline constexpr i32 kMaxDirectorMode = 3;
inline constexpr i32 kMaxEnemyLevelScaling = 6;
inline constexpr i32 kMaxRecoveryMode = 3;
inline constexpr i32 kMaxRegenMode = 4;
inline constexpr i32 kMinRegenPercent = -200;
inline constexpr i32 kMaxRegenPercent = 300;
inline constexpr i32 kDefaultFieldRegenPercent = 50;
inline constexpr i32 kMaxBattleRegenPercent = 100;
inline constexpr i32 kMaxPartyChangeMode = 2;
inline constexpr i32 kMaxSpellCritPercent = 100;

struct AssistSettings {
    bool no_random_encounters = false;
    bool fast_run = false;
    i32 fast_run_speed = kDefaultFastRunSpeedPercent;
    i32 leveling_speed = kDefaultLevelingSpeedPercent;
    i32 currency_multiplier = 1;
    i32 drop_rate_multiplier = 1;
    i32 item_multiplier = 1;
    i32 encounter_rate = kDefaultEncounterRatePercent;
    i32 bench_exp_percent = 0;
    i32 learn_rate_mode = 0;
    i32 steal_rate_mode = 0;
    i32 escape_rate_mode = 0;
    i32 learn_rate_percent = kDefaultRatePercent;
    i32 steal_rate_percent = kDefaultRatePercent;
    i32 escape_rate_percent = kDefaultRatePercent;
    i32 scaling_curve = 0;
    i32 enemy_pack_scaling = 0;
    i32 boss_scaling_mode = 0;
    i32 max_level = kDefaultMaxLevel;
    i32 post_battle_recovery = 0;
    i32 battle_regen_percent = 0;
    i32 magic_int_scaling = 0;
    i32 healing_int_scaling = 0;
    i32 skill_pwr_scaling = 0;
    i32 crit_agi_scaling = 0;
    i32 turn_speed_scaling = 0;
    i32 spell_crit_percent = 0;
    i32 difficulty_scaling_mode = 0;
    i32 enemy_level_scaling = 0;
    i32 enemy_level_offset = 0;
    i32 enemy_level_target = 0;
    i32 world_tier = 0;
    i32 adaptive_director = 0;
    i32 field_step_regen = 0;
    i32 field_step_regen_percent = kDefaultFieldRegenPercent;
    i32 ap_cost_percent = kDefaultApCostPercent;
    i32 shop_buy_percent = kDefaultShopPricePercent;
    i32 shop_sell_percent = kDefaultShopPricePercent;
    bool always_run = false;
    bool always_sort = false;
    bool second_wind = false;
    bool shared_training = false;
    bool uncapped_damage = false;
    i32 party_change_anywhere = 0;
    i32 level_lock = 0;

    [[nodiscard]] constexpr bool operator==(const AssistSettings&) const noexcept = default;
};

struct DebugSettings {
    Str log_level{};
    Str log_channels{};
    bool debug_vram = false;
    bool debug_noclip = false;
    bool developer_mode = false;

    [[nodiscard]] bool operator==(const DebugSettings&) const noexcept = default;
};

// Owning value for dynamically registered mod/runtime settings.
using DynamicSettingValue = std::variant<std::monostate, bool, i32, f32, Str, std::vector<Str>>;

struct DynamicSettingEntry {
    Str id{};
    DynamicSettingValue value{};

    [[nodiscard]] bool operator==(const DynamicSettingEntry&) const noexcept = default;
};

// Owning value for preserving unknown TOML entries across load/save round-trips.
using UnknownTomlValue =
    std::variant<bool, i64, f64, Str, std::vector<Str>, std::vector<i64>, std::vector<f64>, std::vector<bool>>;

struct UnknownTomlEntry {
    Str section{};
    Str key{};
    UnknownTomlValue value{false};

    [[nodiscard]] bool operator==(const UnknownTomlEntry&) const noexcept = default;
};

// Top-level client settings composed of independent domain slices.
struct ClientSettings {
    VideoSettings video{};
    AudioSettings audio{};
    GameplaySettings gameplay{};
    UiSettings ui{};
    ModSettings mods{};
    AssistSettings assist{};
    DebugSettings debug{};
    std::vector<DynamicSettingEntry> dynamic_values{};
    std::vector<UnknownTomlEntry> preserved_unknown_toml{};

    [[nodiscard]] bool operator==(const ClientSettings&) const noexcept = default;
};

} // namespace client::settings
