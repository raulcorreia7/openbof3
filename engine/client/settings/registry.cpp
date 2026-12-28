#include <engine/client/settings/registry.hpp>
#include <engine/core/strings.hpp>

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <format>
#include <utility>
#include <vector>

namespace client::settings {
namespace internal {

struct BuiltinChoiceDef {
    StrView config_name{};
    StrView label{};
    i32 value = 0;
};

struct BuiltinAccessor {
    bool (*get_bool)(const ClientSettings&) = nullptr;
    void (*set_bool)(ClientSettings&, bool) = nullptr;
    i32 (*get_int)(const ClientSettings&) = nullptr;
    void (*set_int)(ClientSettings&, i32) = nullptr;
    f32 (*get_float)(const ClientSettings&) = nullptr;
    void (*set_float)(ClientSettings&, f32) = nullptr;
    Str (*get_string)(const ClientSettings&) = nullptr;
    void (*set_string)(ClientSettings&, StrView) = nullptr;
    std::vector<Str> (*get_string_list)(const ClientSettings&) = nullptr;
    void (*set_string_list)(ClientSettings&, std::vector<Str>) = nullptr;
};

struct BuiltinDef {
    StrView id{};
    SettingKind kind = SettingKind::Bool;
    bool has_hard_int_bounds = false;
    i32 int_min = 0;
    i32 int_max = 0;
    i64 hard_int_min = 0;
    i64 hard_int_max = 0;
    f32 float_min = 0.0f;
    f32 float_max = 1.0f;
    IntNormalizerKind int_normalizer = IntNormalizerKind::Clamp;
    Span<const BuiltinChoiceDef> choices{};
    BuiltinAccessor accessor{};
};

constexpr std::array<StrView, 14u> kRetiredVideoKeys = {
    "shadow_maps",           "gi_bounce",        "environment_light",  "mist",
    "footstep_particles",    "yoshikawa_style",  "sprite_lighting",    "character_micro_fx",
    "reactive_world_light",  "dynamic_caustics", "cinematic_vignette", "transition_polish",
    "spell_geometry_polish", "light_shafts",
};

constexpr std::array<BuiltinChoiceDef, 9u> kInternalResChoices = {{
    {"auto", "Auto", static_cast<i32>(kAutoInternalRes)},
    {"1x", "1x", 1},
    {"2x", "2x", 2},
    {"3x", "3x", 3},
    {"4x", "4x", 4},
    {"5x", "5x", 5},
    {"6x", "6x", 6},
    {"7x", "7x", 7},
    {"8x", "8x", 8},
}};

constexpr std::array<BuiltinChoiceDef, 5u> kAspectChoices = {{
    {"fit", "Fit", static_cast<i32>(AspectMode::Fit)},
    {"fit_crt", "Fit CRT", static_cast<i32>(AspectMode::FitCrt)},
    {"stretch", "Stretch", static_cast<i32>(AspectMode::Stretch)},
    {"integer", "Integer", static_cast<i32>(AspectMode::Integer)},
    {"fill", "Fill", static_cast<i32>(AspectMode::Fill)},
}};

constexpr std::array<BuiltinChoiceDef, 6u> kWidescreenChoices = {{
    {"off", "Off", static_cast<i32>(WidescreenMode::Off)},
    {"auto", "Auto", static_cast<i32>(WidescreenMode::Auto)},
    {"16x10", "16:10", static_cast<i32>(WidescreenMode::Aspect16x10)},
    {"16x9", "16:9", static_cast<i32>(WidescreenMode::Aspect16x9)},
    {"21x9", "21:9", static_cast<i32>(WidescreenMode::Aspect21x9)},
    {"32x9", "32:9", static_cast<i32>(WidescreenMode::Aspect32x9)},
}};

constexpr std::array<BuiltinChoiceDef, 3u> kHdrChoices = {{
    {"off", "Off", static_cast<i32>(HdrMode::Off)},
    {"auto", "Auto", static_cast<i32>(HdrMode::Auto)},
    {"on", "On", static_cast<i32>(HdrMode::On)},
}};

constexpr std::array<BuiltinChoiceDef, 5u> kTonemapChoices = {{
    {"none", "None", static_cast<i32>(TonemapMode::None)},
    {"reinhard", "Reinhard", static_cast<i32>(TonemapMode::Reinhard)},
    {"aces", "ACES", static_cast<i32>(TonemapMode::Aces)},
    {"agx", "AgX", static_cast<i32>(TonemapMode::Agx)},
    {"pbr_neutral", "PBR Neutral", static_cast<i32>(TonemapMode::PbrNeutral)},
}};

constexpr std::array<BuiltinChoiceDef, 4u> kPostAaChoices = {{
    {"none", "None", static_cast<i32>(PostAaMode::None)},
    {"fxaa", "FXAA", static_cast<i32>(PostAaMode::Fxaa)},
    {"cmaa2", "CMAA2", static_cast<i32>(PostAaMode::Cmaa2)},
    {"smaa", "SMAA", static_cast<i32>(PostAaMode::Smaa)},
}};

constexpr std::array<BuiltinChoiceDef, 5u> kQualityChoices = {{
    {"off", "Off", 0},
    {"low", "Low", 1},
    {"medium", "Medium", 2},
    {"high", "High", 3},
    {"ultra", "Ultra", 4},
}};

constexpr std::array<BuiltinChoiceDef, 4u> kEffectTierChoices = {{
    {"off", "Off", 0},
    {"subtle", "Subtle", 1},
    {"balanced", "Balanced", 2},
    {"strong", "Strong", 3},
}};

constexpr std::array<BuiltinChoiceDef, 3u> kVsyncChoices = {{
    {"off", "Off", kVsyncOff},
    {"on", "On", kVsyncOn},
    {"auto", "Auto", kVsyncAuto},
}};

constexpr std::array<BuiltinChoiceDef, 4u> kMotionChoices = {{
    {"off", "Off", static_cast<i32>(MotionInterpolationMode::Off)},
    {"standard", "Standard", static_cast<i32>(MotionInterpolationMode::Standard)},
    {"smooth", "Smooth", static_cast<i32>(MotionInterpolationMode::Smooth)},
    {"ultra", "Ultra", static_cast<i32>(MotionInterpolationMode::Ultra)},
}};

constexpr std::array<BuiltinChoiceDef, 3u> kAudioLatencyChoices = {{
    {"low", "Low", 0},
    {"balanced", "Balanced", 1},
    {"safe", "Safe", 2},
}};

constexpr std::array<BuiltinChoiceDef, 3u> kFastForwardAudioChoices = {{
    {"time_stretch", "Time Stretch", kFastForwardAudioTimeStretch},
    {"pitch_shift", "Pitch Shift", kFastForwardAudioPitchShift},
    {"mute", "Mute", kFastForwardAudioMute},
}};

constexpr std::array<BuiltinChoiceDef, 4u> kRngChoices = {{
    {"classic", "Classic", static_cast<i32>(RngMode::Classic)},
    {"smooth", "Smooth", static_cast<i32>(RngMode::Smooth)},
    {"lucky", "Lucky", static_cast<i32>(RngMode::Lucky)},
    {"deterministic", "Deterministic", static_cast<i32>(RngMode::Deterministic)},
}};

constexpr std::array<BuiltinChoiceDef, 3u> kMetricsHudChoices = {{
    {"off", "Off", kMetricsHudOff},
    {"simple", "Simple", kMetricsHudSimple},
    {"detailed", "Detailed", kMetricsHudDetailed},
}};

[[nodiscard]] constexpr i32 NormalizeFrameLimit(i64 raw) noexcept {
    if (raw <= static_cast<i64>(kFrameLimitUnlimited)) return kFrameLimitUnlimited;
    if (raw == static_cast<i64>(kFrameLimitAdaptive)) return kFrameLimitAdaptive;
    if (raw == static_cast<i64>(kFrameLimitFollowVsync)) return kFrameLimitFollowVsync;
    return core::ClampTo<i32>(raw, static_cast<i64>(kMinExplicitFrameLimitFps),
                              static_cast<i64>(kMaxExplicitFrameLimitFps));
}

template <auto Slice, auto Member> constexpr BuiltinDef MakeSliceBool(StrView id) noexcept {
    BuiltinDef def{};
    def.id = id;
    def.kind = SettingKind::Bool;
    def.accessor.get_bool = [](const ClientSettings& s) -> bool { return (s.*Slice).*Member; };
    def.accessor.set_bool = [](ClientSettings& s, bool v) { (s.*Slice).*Member = v; };
    return def;
}

template <auto Slice, auto Member>
constexpr BuiltinDef MakeSliceInt(StrView id, i32 min_val, i32 max_val,
                                  IntNormalizerKind normalizer = IntNormalizerKind::Clamp) noexcept {
    BuiltinDef def{};
    def.id = id;
    def.kind = SettingKind::IntRange;
    def.int_min = min_val;
    def.int_max = max_val;
    def.int_normalizer = normalizer;
    def.accessor.get_int = [](const ClientSettings& s) -> i32 { return static_cast<i32>((s.*Slice).*Member); };
    def.accessor.set_int = [](ClientSettings& s, i32 v) {
        using FieldType = std::remove_cvref_t<decltype((s.*Slice).*Member)>;
        (s.*Slice).*Member = static_cast<FieldType>(v);
    };
    return def;
}

template <auto Slice, auto Member>
constexpr BuiltinDef MakeSliceChoice(StrView id, Span<const BuiltinChoiceDef> choices, bool hard_bounds = false,
                                     i64 hard_min = 0, i64 hard_max = 0) noexcept {
    BuiltinDef def{};
    def.id = id;
    def.kind = SettingKind::Choice;
    def.choices = choices;
    def.has_hard_int_bounds = hard_bounds;
    def.hard_int_min = hard_min;
    def.hard_int_max = hard_max;
    def.accessor.get_int = [](const ClientSettings& s) -> i32 { return static_cast<i32>((s.*Slice).*Member); };
    def.accessor.set_int = [](ClientSettings& s, i32 v) {
        using FieldType = std::remove_cvref_t<decltype((s.*Slice).*Member)>;
        (s.*Slice).*Member = static_cast<FieldType>(v);
    };
    return def;
}

template <auto Slice, auto Member> constexpr BuiltinDef MakeSliceFloat(StrView id, f32 min_val, f32 max_val) noexcept {
    BuiltinDef def{};
    def.id = id;
    def.kind = SettingKind::FloatRange;
    def.float_min = min_val;
    def.float_max = max_val;
    def.accessor.get_float = [](const ClientSettings& s) -> f32 { return (s.*Slice).*Member; };
    def.accessor.set_float = [](ClientSettings& s, f32 v) { (s.*Slice).*Member = v; };
    return def;
}

template <auto Slice, auto Member> constexpr BuiltinDef MakeSliceString(StrView id) noexcept {
    BuiltinDef def{};
    def.id = id;
    def.kind = SettingKind::String;
    def.accessor.get_string = [](const ClientSettings& s) -> Str { return (s.*Slice).*Member; };
    def.accessor.set_string = [](ClientSettings& s, StrView v) { (s.*Slice).*Member = Str{v}; };
    return def;
}

template <auto Slice, auto Member> constexpr BuiltinDef MakeSliceStringList(StrView id) noexcept {
    BuiltinDef def{};
    def.id = id;
    def.kind = SettingKind::StringList;
    def.accessor.get_string_list = [](const ClientSettings& s) -> std::vector<Str> { return (s.*Slice).*Member; };
    def.accessor.set_string_list = [](ClientSettings& s, std::vector<Str> v) { (s.*Slice).*Member = std::move(v); };
    return def;
}

constexpr std::array<BuiltinDef, 53u> kVideoSpecs = {{
    MakeSliceChoice<&ClientSettings::video, &VideoSettings::internal_res>(
        "video.internal_res", kInternalResChoices, true, 0, static_cast<i64>(kMaxInternalResSetting)),
    MakeSliceInt<&ClientSettings::video, &VideoSettings::window_width>("video.window_width", 0,
                                                                       static_cast<i32>(kMaxWindowDimension)),
    MakeSliceInt<&ClientSettings::video, &VideoSettings::window_height>("video.window_height", 0,
                                                                        static_cast<i32>(kMaxWindowDimension)),
    MakeSliceBool<&ClientSettings::video, &VideoSettings::fullscreen>("video.fullscreen"),
    MakeSliceChoice<&ClientSettings::video, &VideoSettings::aspect_mode>("video.aspect_mode", kAspectChoices),
    MakeSliceChoice<&ClientSettings::video, &VideoSettings::widescreen_mode>("video.widescreen_mode",
                                                                             kWidescreenChoices),
    MakeSliceBool<&ClientSettings::video, &VideoSettings::linear_filter>("video.linear_filter"),
    MakeSliceInt<&ClientSettings::video, &VideoSettings::present_shader>("video.present_shader", 0, kMaxPresentShader),
    MakeSliceInt<&ClientSettings::video, &VideoSettings::tex_3d_filter>("video.tex_3d_filter", 0, kMaxTex3dFilter),
    MakeSliceInt<&ClientSettings::video, &VideoSettings::pixel_art_smoothing>("video.pixel_art_smoothing", 0,
                                                                              kMaxPixelArtSmoothing),
    MakeSliceInt<&ClientSettings::video, &VideoSettings::occlusion_reveal>("video.occlusion_reveal", 0,
                                                                           kMaxOcclusionReveal),
    MakeSliceInt<&ClientSettings::video, &VideoSettings::texture_scale>("video.texture_scale", 0, kMaxTextureScale),
    MakeSliceInt<&ClientSettings::video, &VideoSettings::texture_policy>("video.texture_policy", 0, kMaxTexturePolicy),
    MakeSliceInt<&ClientSettings::video, &VideoSettings::aa_mode>("video.aa_mode", 0, kMaxAaMode),
    MakeSliceInt<&ClientSettings::video, &VideoSettings::dither_mode>("video.dither_mode", 0, kMaxDitherMode),
    MakeSliceBool<&ClientSettings::video, &VideoSettings::color_24bit>("video.color_24bit"),
    MakeSliceBool<&ClientSettings::video, &VideoSettings::chroma_smooth>("video.chroma_smooth"),
    MakeSliceChoice<&ClientSettings::video, &VideoSettings::hdr_mode>("video.hdr_mode", kHdrChoices),
    MakeSliceInt<&ClientSettings::video, &VideoSettings::hdr_peak_nits>("video.hdr_peak_nits", kMinHdrPeakNits,
                                                                        kMaxHdrPeakNits),
    MakeSliceInt<&ClientSettings::video, &VideoSettings::hdr_paper_white_nits>(
        "video.hdr_paper_white_nits", kMinHdrPaperWhiteNits, kMaxHdrPaperWhiteNits),
    MakeSliceChoice<&ClientSettings::video, &VideoSettings::tonemap_mode>("video.tonemap_mode", kTonemapChoices),
    MakeSliceChoice<&ClientSettings::video, &VideoSettings::post_aa_mode>("video.post_aa_mode", kPostAaChoices),
    MakeSliceInt<&ClientSettings::video, &VideoSettings::display_effect>("video.display_effect", 0, kMaxDisplayEffect),
    MakeSliceInt<&ClientSettings::video, &VideoSettings::cas_sharpness>("video.cas_sharpness", 0, kMaxCasSharpness),
    MakeSliceChoice<&ClientSettings::video, &VideoSettings::radiance_cascades>("video.radiance_cascades",
                                                                               kQualityChoices),
    MakeSliceBool<&ClientSettings::video, &VideoSettings::radiance_all_lighting>("video.radiance_all_lighting"),
    MakeSliceBool<&ClientSettings::video, &VideoSettings::diorama_details>("video.diorama_details"),
    MakeSliceBool<&ClientSettings::video, &VideoSettings::reduced_motion>("video.reduced_motion"),
    MakeSliceChoice<&ClientSettings::video, &VideoSettings::soft_shadows>("video.soft_shadows", kQualityChoices),
    MakeSliceInt<&ClientSettings::video, &VideoSettings::light_intensity>("video.light_intensity", 0, kMaxLightPercent),
    MakeSliceInt<&ClientSettings::video, &VideoSettings::light_reach>("video.light_reach", 0, kMaxLightPercent),
    MakeSliceInt<&ClientSettings::video, &VideoSettings::shadow_strength>("video.shadow_strength", 0, kMaxLightPercent),
    MakeSliceChoice<&ClientSettings::video, &VideoSettings::ambient_occlusion>("video.ambient_occlusion",
                                                                               kQualityChoices),
    MakeSliceChoice<&ClientSettings::video, &VideoSettings::rim_lighting>("video.rim_lighting", kEffectTierChoices),
    MakeSliceChoice<&ClientSettings::video, &VideoSettings::bloom>("video.bloom", kEffectTierChoices),
    MakeSliceChoice<&ClientSettings::video, &VideoSettings::contact_shadows>("video.contact_shadows",
                                                                             kEffectTierChoices),
    MakeSliceChoice<&ClientSettings::video, &VideoSettings::pbr_micro_relief>("video.pbr_micro_relief",
                                                                              kEffectTierChoices),
    MakeSliceChoice<&ClientSettings::video, &VideoSettings::pbr_shading>("video.pbr_shading", kEffectTierChoices),
    MakeSliceChoice<&ClientSettings::video, &VideoSettings::ambient_particles>("video.ambient_particles",
                                                                               kEffectTierChoices),
    MakeSliceBool<&ClientSettings::video, &VideoSettings::area_atmospheres>("video.area_atmospheres"),
    MakeSliceChoice<&ClientSettings::video, &VideoSettings::water_effects>("video.water_effects", kEffectTierChoices),
    MakeSliceInt<&ClientSettings::video, &VideoSettings::day_night_cycle>("video.day_night_cycle", 0, kMaxClockMode),
    MakeSliceInt<&ClientSettings::video, &VideoSettings::weather>("video.weather", 0, kMaxWeatherMode),
    MakeSliceInt<&ClientSettings::video, &VideoSettings::color_grade>("video.color_grade", 0, kMaxColorGradeMode),
    MakeSliceChoice<&ClientSettings::video, &VideoSettings::depth_fog>("video.depth_fog", kEffectTierChoices),
    MakeSliceChoice<&ClientSettings::video, &VideoSettings::scene_detail>("video.scene_detail", kEffectTierChoices),
    MakeSliceChoice<&ClientSettings::video, &VideoSettings::surface_sheen>("video.surface_sheen", kEffectTierChoices),
    MakeSliceChoice<&ClientSettings::video, &VideoSettings::depth_of_field>("video.depth_of_field", kEffectTierChoices),
    MakeSliceChoice<&ClientSettings::video, &VideoSettings::vsync_mode>("video.vsync_mode", kVsyncChoices),
    MakeSliceInt<&ClientSettings::video, &VideoSettings::frame_limit>(
        "video.frame_limit", kFrameLimitUnlimited, kMaxExplicitFrameLimitFps, IntNormalizerKind::FrameLimit),
    MakeSliceBool<&ClientSettings::video, &VideoSettings::decoupled_render>("video.decoupled_render"),
    MakeSliceBool<&ClientSettings::video, &VideoSettings::precise_geometry>("video.precise_geometry"),
    MakeSliceChoice<&ClientSettings::video, &VideoSettings::motion_interpolation>("video.motion_interpolation",
                                                                                  kMotionChoices),
}};

constexpr std::array<BuiltinDef, 14u> kAudioSpecs = {{
    MakeSliceFloat<&ClientSettings::audio, &AudioSettings::volume>("audio.volume", kMinAudioVolume, kMaxAudioVolume),
    MakeSliceFloat<&ClientSettings::audio, &AudioSettings::music_volume>("audio.music_volume", kMinAudioVolume,
                                                                         kMaxAudioVolume),
    MakeSliceFloat<&ClientSettings::audio, &AudioSettings::sfx_volume>("audio.sfx_volume", kMinAudioVolume,
                                                                       kMaxAudioVolume),
    MakeSliceChoice<&ClientSettings::audio, &AudioSettings::audio_latency_mode>("audio.audio_latency_mode",
                                                                                kAudioLatencyChoices),
    MakeSliceBool<&ClientSettings::audio, &AudioSettings::audio_low_pass>("audio.audio_low_pass"),
    MakeSliceInt<&ClientSettings::audio, &AudioSettings::audio_character>("audio.audio_character", 0,
                                                                          kMaxAudioCharacter),
    MakeSliceInt<&ClientSettings::audio, &AudioSettings::audio_voice_interpolation>("audio.audio_voice_interpolation",
                                                                                    0, kMaxVoiceInterpolation),
    MakeSliceInt<&ClientSettings::audio, &AudioSettings::audio_mix_quality>("audio.audio_mix_quality", 0,
                                                                            kMaxMixQuality),
    MakeSliceFloat<&ClientSettings::audio, &AudioSettings::audio_stereo_width>("audio.audio_stereo_width",
                                                                               kMinStereoWidth, kMaxStereoWidth),
    MakeSliceBool<&ClientSettings::audio, &AudioSettings::muted>("audio.muted"),
    MakeSliceBool<&ClientSettings::audio, &AudioSettings::mute_output>("audio.mute_output"),
    MakeSliceBool<&ClientSettings::audio, &AudioSettings::mute_on_focus_loss>("audio.mute_on_focus_loss"),
    MakeSliceBool<&ClientSettings::audio, &AudioSettings::pause_on_focus_loss>("audio.pause_on_focus_loss"),
    MakeSliceString<&ClientSettings::audio, &AudioSettings::audio_device>("audio.audio_device"),
}};

constexpr std::array<BuiltinDef, 39u> kGameplaySpecs = {{
    MakeSliceInt<&ClientSettings::gameplay, &GameplaySettings::fast_forward_speed>(
        "gameplay.fast_forward_speed", 0, static_cast<i32>(kMaxFastForwardSpeed)),
    MakeSliceBool<&ClientSettings::gameplay, &GameplaySettings::fast_forward_toggle>("gameplay.fast_forward_toggle"),
    MakeSliceBool<&ClientSettings::gameplay, &GameplaySettings::battle_fast_forward>("gameplay.battle_fast_forward"),
    MakeSliceChoice<&ClientSettings::gameplay, &GameplaySettings::fast_forward_audio>("gameplay.fast_forward_audio",
                                                                                      kFastForwardAudioChoices),
    MakeSliceBool<&ClientSettings::gameplay, &GameplaySettings::rewind_enabled>("gameplay.rewind_enabled"),
    MakeSliceInt<&ClientSettings::gameplay, &GameplaySettings::rewind_memory_mb>(
        "gameplay.rewind_memory_mb", kMinRewindMemoryMb, kMaxRewindMemoryMb),
    MakeSliceInt<&ClientSettings::gameplay, &GameplaySettings::glyph_style>("gameplay.glyph_style", 0, kMaxGlyphStyle),
    MakeSliceInt<&ClientSettings::gameplay, &GameplaySettings::vibration_strength>("gameplay.vibration_strength", 0,
                                                                                   kMaxVibrationStrength),
    MakeSliceBool<&ClientSettings::gameplay, &GameplaySettings::vibration_combat>("gameplay.vibration_combat"),
    MakeSliceBool<&ClientSettings::gameplay, &GameplaySettings::vibration_field>("gameplay.vibration_field"),
    MakeSliceBool<&ClientSettings::gameplay, &GameplaySettings::vibration_ui>("gameplay.vibration_ui"),
    MakeSliceInt<&ClientSettings::gameplay, &GameplaySettings::screen_shake>("gameplay.screen_shake", 0,
                                                                             kMaxScreenShake),
    MakeSliceBool<&ClientSettings::gameplay, &GameplaySettings::feedback_audio_ducking>(
        "gameplay.feedback_audio_ducking"),
    MakeSliceBool<&ClientSettings::gameplay, &GameplaySettings::turbo_confirm>("gameplay.turbo_confirm"),
    MakeSliceInt<&ClientSettings::gameplay, &GameplaySettings::touch_opacity>("gameplay.touch_opacity", 0,
                                                                              kMaxTouchOpacity),
    MakeSliceInt<&ClientSettings::gameplay, &GameplaySettings::touch_scale>("gameplay.touch_scale", kMinTouchScale,
                                                                            kMaxTouchScale),
    MakeSliceInt<&ClientSettings::gameplay, &GameplaySettings::touch_layout>("gameplay.touch_layout", 0,
                                                                             kMaxTouchLayout),
    MakeSliceInt<&ClientSettings::gameplay, &GameplaySettings::touch_stick_mode>("gameplay.touch_stick_mode", 0,
                                                                                 kMaxTouchStickMode),
    MakeSliceBool<&ClientSettings::gameplay, &GameplaySettings::touch_haptics>("gameplay.touch_haptics"),
    MakeSliceBool<&ClientSettings::gameplay, &GameplaySettings::touch_auto_dim>("gameplay.touch_auto_dim"),
    MakeSliceBool<&ClientSettings::gameplay, &GameplaySettings::input_display>("gameplay.input_display"),
    MakeSliceBool<&ClientSettings::gameplay, &GameplaySettings::info_panel>("gameplay.info_panel"),
    MakeSliceBool<&ClientSettings::gameplay, &GameplaySettings::suspend_on_quit>("gameplay.suspend_on_quit"),
    MakeSliceBool<&ClientSettings::gameplay, &GameplaySettings::auto_save_area>("gameplay.auto_save_area"),
    MakeSliceBool<&ClientSettings::gameplay, &GameplaySettings::skip_logo>("gameplay.skip_logo"),
    MakeSliceInt<&ClientSettings::gameplay, &GameplaySettings::opening_movie_tier>("gameplay.opening_movie_tier", 0,
                                                                                   kMaxOpeningMovieTier),
    MakeSliceBool<&ClientSettings::gameplay, &GameplaySettings::title_settings_shortcut>(
        "gameplay.title_settings_shortcut"),
    MakeSliceInt<&ClientSettings::gameplay, &GameplaySettings::crash_backup_minutes>(
        "gameplay.crash_backup_minutes", kMinCrashBackupMinutes, kMaxCrashBackupMinutes),
    MakeSliceBool<&ClientSettings::gameplay, &GameplaySettings::fast_load>("gameplay.fast_load"),
    MakeSliceBool<&ClientSettings::gameplay, &GameplaySettings::loading_turbo>("gameplay.loading_turbo"),
    MakeSliceBool<&ClientSettings::gameplay, &GameplaySettings::asset_cache>("gameplay.asset_cache"),
    MakeSliceBool<&ClientSettings::gameplay, &GameplaySettings::async_texture_decode>("gameplay.async_texture_decode"),
    MakeSliceBool<&ClientSettings::gameplay, &GameplaySettings::async_rewind>("gameplay.async_rewind"),
    MakeSliceInt<&ClientSettings::gameplay, &GameplaySettings::message_speed>("gameplay.message_speed",
                                                                              kInstantMessageSpeed, kMaxMessageSpeed),
    MakeSliceBool<&ClientSettings::gameplay, &GameplaySettings::quick_title>("gameplay.quick_title"),
    MakeSliceChoice<&ClientSettings::gameplay, &GameplaySettings::rng_mode>("gameplay.rng_mode", kRngChoices),
    MakeSliceBool<&ClientSettings::gameplay, &GameplaySettings::intro_fade>("gameplay.intro_fade"),
    MakeSliceString<&ClientSettings::gameplay, &GameplaySettings::save_slot1>("gameplay.save_slot1"),
    MakeSliceString<&ClientSettings::gameplay, &GameplaySettings::save_slot2>("gameplay.save_slot2"),
}};

constexpr std::array<BuiltinDef, 6u> kUiSpecs = {{
    MakeSliceBool<&ClientSettings::ui, &UiSettings::flash_reduction>("ui.flash_reduction"),
    MakeSliceChoice<&ClientSettings::ui, &UiSettings::metrics_hud_mode>("ui.metrics_hud_mode", kMetricsHudChoices),
    MakeSliceInt<&ClientSettings::ui, &UiSettings::hud_opacity>("ui.hud_opacity", kMinHudOpacity, kMaxHudOpacity),
    MakeSliceInt<&ClientSettings::ui, &UiSettings::hud_corner>("ui.hud_corner", 0, kMaxHudCorner),
    MakeSliceInt<&ClientSettings::ui, &UiSettings::ui_font>("ui.ui_font", 0, kMaxUiFont),
    MakeSliceInt<&ClientSettings::ui, &UiSettings::ui_scale_percent>("ui.ui_scale_percent", kMinUiScalePercent,
                                                                     kMaxUiScalePercent),
}};

constexpr std::array<BuiltinDef, 24u> kModSpecs = {{
    MakeSliceBool<&ClientSettings::mods, &ModSettings::achievements_enabled>("mods.achievements_enabled"),
    MakeSliceBool<&ClientSettings::mods, &ModSettings::achievements_hardcore>("mods.achievements_hardcore"),
    MakeSliceBool<&ClientSettings::mods, &ModSettings::achievements_notifications>("mods.achievements_notifications"),
    MakeSliceString<&ClientSettings::mods, &ModSettings::achievements_username>("mods.achievements_username"),
    MakeSliceBool<&ClientSettings::mods, &ModSettings::update_check_automatically>("mods.update_check_automatically"),
    MakeSliceString<&ClientSettings::mods, &ModSettings::update_skip_version>("mods.update_skip_version"),
    MakeSliceString<&ClientSettings::mods, &ModSettings::update_channel>("mods.update_channel"),
    MakeSliceString<&ClientSettings::mods, &ModSettings::update_target>("mods.update_target"),
    MakeSliceString<&ClientSettings::mods, &ModSettings::update_repository>("mods.update_repository"),
    MakeSliceString<&ClientSettings::mods, &ModSettings::update_feed_url>("mods.update_feed_url"),
    MakeSliceString<&ClientSettings::mods, &ModSettings::update_download_base>("mods.update_download_base"),
    MakeSliceBool<&ClientSettings::mods, &ModSettings::update_allow_custom_source>("mods.update_allow_custom_source"),
    MakeSliceBool<&ClientSettings::mods, &ModSettings::update_prompt_enabled>("mods.update_prompt_enabled"),
    MakeSliceBool<&ClientSettings::mods, &ModSettings::update_auto_apply>("mods.update_auto_apply"),
    MakeSliceBool<&ClientSettings::mods, &ModSettings::update_show_changelog>("mods.update_show_changelog"),
    MakeSliceInt<&ClientSettings::mods, &ModSettings::update_prompt_timeout_seconds>(
        "mods.update_prompt_timeout_seconds", 0, kMaxUpdatePromptTimeoutSeconds),
    MakeSliceInt<&ClientSettings::mods, &ModSettings::update_check_frequency_hours>("mods.update_check_frequency_hours",
                                                                                    0, kMaxUpdateCheckFrequencyHours),
    MakeSliceBool<&ClientSettings::mods, &ModSettings::content_enabled>("mods.content_enabled"),
    MakeSliceBool<&ClientSettings::mods, &ModSettings::content_auto_update>("mods.content_auto_update"),
    MakeSliceBool<&ClientSettings::mods, &ModSettings::content_allow_custom_source>("mods.content_allow_custom_source"),
    MakeSliceString<&ClientSettings::mods, &ModSettings::content_manifest_url>("mods.content_manifest_url"),
    MakeSliceString<&ClientSettings::mods, &ModSettings::content_manifest_file>("mods.content_manifest_file"),
    MakeSliceBool<&ClientSettings::mods, &ModSettings::allow_native_mods>("mods.allow_native_mods"),
    MakeSliceStringList<&ClientSettings::mods, &ModSettings::mod_catalog_urls>("mods.mod_catalog_urls"),
}};

constexpr std::array<BuiltinDef, 45u> kAssistSpecs = {{
    MakeSliceBool<&ClientSettings::assist, &AssistSettings::no_random_encounters>("assist.no_random_encounters"),
    MakeSliceBool<&ClientSettings::assist, &AssistSettings::fast_run>("assist.fast_run"),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::fast_run_speed>(
        "assist.fast_run_speed", kMinFastRunSpeedPercent, kMaxFastRunSpeedPercent),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::leveling_speed>(
        "assist.leveling_speed", kMinLevelingSpeedPercent, kMaxLevelingSpeedPercent),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::currency_multiplier>(
        "assist.currency_multiplier", kMinAssistMultiplier, kMaxAssistMultiplier),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::drop_rate_multiplier>(
        "assist.drop_rate_multiplier", kMinAssistMultiplier, kMaxAssistMultiplier),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::item_multiplier>("assist.item_multiplier",
                                                                            kMinAssistMultiplier, kMaxAssistMultiplier),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::encounter_rate>(
        "assist.encounter_rate", kMinEncounterRatePercent, kMaxEncounterRatePercent),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::bench_exp_percent>("assist.bench_exp_percent",
                                                                              kMinBenchExpPercent, kMaxBenchExpPercent),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::learn_rate_mode>("assist.learn_rate_mode", 0, kMaxRateMode),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::steal_rate_mode>("assist.steal_rate_mode", 0, kMaxRateMode),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::escape_rate_mode>("assist.escape_rate_mode", 0,
                                                                             kMaxRateMode),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::learn_rate_percent>("assist.learn_rate_percent",
                                                                               kMinRatePercent, kMaxRatePercent),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::steal_rate_percent>("assist.steal_rate_percent",
                                                                               kMinRatePercent, kMaxRatePercent),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::escape_rate_percent>("assist.escape_rate_percent",
                                                                                kMinRatePercent, kMaxRatePercent),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::scaling_curve>("assist.scaling_curve", 0, kMaxScalingCurve),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::enemy_pack_scaling>("assist.enemy_pack_scaling", 0,
                                                                               kMaxEnemyPackScaling),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::boss_scaling_mode>("assist.boss_scaling_mode", 0,
                                                                              kMaxBossScalingMode),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::max_level>("assist.max_level", kMinMaxLevel,
                                                                      kUnlockedMaxLevel),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::post_battle_recovery>("assist.post_battle_recovery", 0,
                                                                                 kMaxRecoveryMode),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::battle_regen_percent>("assist.battle_regen_percent", 0,
                                                                                 kMaxBattleRegenPercent),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::magic_int_scaling>(
        "assist.magic_int_scaling", kMinCombatScalingPercent, kMaxCombatScalingPercent),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::healing_int_scaling>(
        "assist.healing_int_scaling", kMinCombatScalingPercent, kMaxCombatScalingPercent),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::skill_pwr_scaling>(
        "assist.skill_pwr_scaling", kMinCombatScalingPercent, kMaxCombatScalingPercent),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::crit_agi_scaling>(
        "assist.crit_agi_scaling", kMinCombatScalingPercent, kMaxCombatScalingPercent),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::turn_speed_scaling>(
        "assist.turn_speed_scaling", kMinCombatScalingPercent, kMaxCombatScalingPercent),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::spell_crit_percent>("assist.spell_crit_percent", 0,
                                                                               kMaxSpellCritPercent),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::difficulty_scaling_mode>("assist.difficulty_scaling_mode", 0,
                                                                                    kMaxDifficultyMode),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::enemy_level_scaling>("assist.enemy_level_scaling", 0,
                                                                                kMaxEnemyLevelScaling),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::enemy_level_offset>("assist.enemy_level_offset",
                                                                               kMinLevelOffset, kMaxLevelOffset),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::enemy_level_target>("assist.enemy_level_target", 0,
                                                                               kUnlockedMaxLevel),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::world_tier>("assist.world_tier", 0, kMaxWorldTier),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::adaptive_director>("assist.adaptive_director", 0,
                                                                              kMaxDirectorMode),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::field_step_regen>("assist.field_step_regen", 0,
                                                                             kMaxRegenMode),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::field_step_regen_percent>(
        "assist.field_step_regen_percent", kMinRegenPercent, kMaxRegenPercent),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::ap_cost_percent>("assist.ap_cost_percent", kMinApCostPercent,
                                                                            kMaxApCostPercent),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::shop_buy_percent>(
        "assist.shop_buy_percent", kMinShopPricePercent, kMaxShopPricePercent),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::shop_sell_percent>(
        "assist.shop_sell_percent", kMinShopPricePercent, kMaxShopPricePercent),
    MakeSliceBool<&ClientSettings::assist, &AssistSettings::always_run>("assist.always_run"),
    MakeSliceBool<&ClientSettings::assist, &AssistSettings::always_sort>("assist.always_sort"),
    MakeSliceBool<&ClientSettings::assist, &AssistSettings::second_wind>("assist.second_wind"),
    MakeSliceBool<&ClientSettings::assist, &AssistSettings::shared_training>("assist.shared_training"),
    MakeSliceBool<&ClientSettings::assist, &AssistSettings::uncapped_damage>("assist.uncapped_damage"),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::party_change_anywhere>("assist.party_change_anywhere", 0,
                                                                                  kMaxPartyChangeMode),
    MakeSliceInt<&ClientSettings::assist, &AssistSettings::level_lock>("assist.level_lock", 0, kUnlockedMaxLevel),
}};

constexpr std::array<BuiltinDef, 5u> kDebugSpecs = {{
    MakeSliceString<&ClientSettings::debug, &DebugSettings::log_level>("debug.log_level"),
    MakeSliceString<&ClientSettings::debug, &DebugSettings::log_channels>("debug.log_channels"),
    MakeSliceBool<&ClientSettings::debug, &DebugSettings::debug_vram>("debug.debug_vram"),
    MakeSliceBool<&ClientSettings::debug, &DebugSettings::debug_noclip>("debug.debug_noclip"),
    MakeSliceBool<&ClientSettings::debug, &DebugSettings::developer_mode>("debug.developer_mode"),
}};

struct BuiltinTables {
    std::vector<SettingSpec> specs{};
    std::vector<BuiltinAccessor> accessors{};
};

[[nodiscard]] BuiltinTables BuildBuiltinTables() {
    BuiltinTables tables{};
    const usize total = kVideoSpecs.size() + kAudioSpecs.size() + kGameplaySpecs.size() + kUiSpecs.size() +
                        kModSpecs.size() + kAssistSpecs.size() + kDebugSpecs.size();
    tables.specs.reserve(total);
    tables.accessors.reserve(total);

    const auto append = [&tables](Span<const BuiltinDef> slice) {
        for (const BuiltinDef& def : slice) {
            SettingSpec spec{};
            spec.id = Str{def.id};
            spec.kind = def.kind;
            spec.has_hard_int_bounds = def.has_hard_int_bounds;
            spec.int_min = def.int_min;
            spec.int_max = def.int_max;
            spec.hard_int_min = def.hard_int_min;
            spec.hard_int_max = def.hard_int_max;
            spec.float_min = def.float_min;
            spec.float_max = def.float_max;
            spec.int_normalizer = def.int_normalizer;
            spec.choices.reserve(def.choices.size());
            for (const BuiltinChoiceDef& ch : def.choices) {
                spec.choices.push_back(SettingChoice{Str{ch.config_name}, Str{ch.label}, ch.value});
            }
            spec.builtin_binding = static_cast<u16>(tables.accessors.size() + 1u);
            tables.accessors.push_back(def.accessor);
            tables.specs.push_back(std::move(spec));
        }
    };

    append(kVideoSpecs);
    append(kAudioSpecs);
    append(kGameplaySpecs);
    append(kUiSpecs);
    append(kModSpecs);
    append(kAssistSpecs);
    append(kDebugSpecs);
    return tables;
}

[[nodiscard]] const BuiltinTables& GetBuiltinTables() noexcept {
    static const BuiltinTables tables = BuildBuiltinTables();
    return tables;
}

[[nodiscard]] const BuiltinAccessor* FindBuiltinAccessor(u16 binding) noexcept {
    if (binding == kDynamicSettingBinding) return nullptr;
    const auto& accessors = GetBuiltinTables().accessors;
    const auto idx = static_cast<usize>(binding - 1u);
    return idx < accessors.size() ? &accessors[idx] : nullptr;
}

[[nodiscard]] const DynamicSettingValue* FindDynamicValue(const ClientSettings& settings, StrView id) noexcept {
    const auto it = std::ranges::find(settings.dynamic_values, id, &DynamicSettingEntry::id);
    return it == settings.dynamic_values.end() ? nullptr : &it->value;
}

void StoreDynamicValue(ClientSettings& settings, StrView id, DynamicSettingValue value) {
    const auto it = std::ranges::find(settings.dynamic_values, id, &DynamicSettingEntry::id);
    if (it != settings.dynamic_values.end()) {
        it->value = std::move(value);
        return;
    }
    settings.dynamic_values.push_back(DynamicSettingEntry{Str{id}, std::move(value)});
}

[[nodiscard]] bool SetError(Str* out_error, Str message) {
    if (out_error != nullptr) *out_error = std::move(message);
    return false;
}

[[nodiscard]] Opt<i64> ParseStrictI64(StrView text) noexcept {
    if (text.empty()) return std::nullopt;
    i64 num = 0;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), num);
    if (ec != std::errc{} || ptr != text.data() + text.size()) return std::nullopt;
    return num;
}

[[nodiscard]] Opt<bool> ParseBoolToken(StrView text) {
    const Str lower = core::ToLowerAscii(core::TrimAscii(text));
    if (lower == "true" || lower == "1" || lower == "on" || lower == "yes") return true;
    if (lower == "false" || lower == "0" || lower == "off" || lower == "no") return false;
    return std::nullopt;
}

[[nodiscard]] bool ApplyChoiceText(const SettingSpec& spec, StrView trimmed, ClientSettings& out, Str* out_error) {
    if (const Opt<i32> named = MatchChoiceToken(spec, trimmed)) {
        return WriteSettingInt(spec, out, *named)
                   ? true
                   : SetError(out_error, std::format(R"(setting "{}" is read-only)", spec.id));
    }
    if (const Opt<i64> num = ParseStrictI64(trimmed)) {
        if (const Opt<i32> matched = MatchChoiceValue(spec, *num)) {
            return WriteSettingInt(spec, out, *matched)
                       ? true
                       : SetError(out_error, std::format(R"(setting "{}" is read-only)", spec.id));
        }
        if (spec.has_hard_int_bounds) {
            const i32 clamped = core::ClampTo<i32>(*num, spec.hard_int_min, spec.hard_int_max);
            return WriteSettingInt(spec, out, clamped)
                       ? true
                       : SetError(out_error, std::format(R"(setting "{}" is read-only)", spec.id));
        }
        return SetError(out_error, std::format(R"(invalid choice "{}" for "{}")", trimmed, spec.id));
    }
    return SetError(out_error, std::format(R"(unknown choice "{}" for "{}")", trimmed, spec.id));
}

[[nodiscard]] bool ApplyFloatText(const SettingSpec& spec, StrView trimmed, ClientSettings& out, Str* out_error) {
    if (trimmed.empty()) {
        return SetError(out_error, std::format(R"(expected number for "{}" (got "{}"))", spec.id, trimmed));
    }
    const Str buf{trimmed};
    core::c8* end = nullptr;
    errno = 0;
    const f64 parsed = std::strtod(buf.c_str(), &end);
    if (errno == ERANGE || end != buf.c_str() + buf.size() || !std::isfinite(parsed)) {
        return SetError(out_error, std::format(R"(expected finite number for "{}" (got "{}"))", spec.id, trimmed));
    }
    const f32 clamped = std::clamp(static_cast<f32>(parsed), spec.float_min, spec.float_max);
    return WriteSettingFloat(spec, out, clamped)
               ? true
               : SetError(out_error, std::format(R"(setting "{}" is read-only)", spec.id));
}

[[nodiscard]] Str UnquoteToken(StrView token) {
    const StrView trimmed = core::TrimAscii(token);
    if (trimmed.size() >= 2u && trimmed.front() == '"' && trimmed.back() == '"') {
        return Str{trimmed.substr(1u, trimmed.size() - 2u)};
    }
    return Str{trimmed};
}

[[nodiscard]] bool ApplyStringListText(const SettingSpec& spec, StrView trimmed, ClientSettings& out, Str* out_error) {
    StrView inner = trimmed;
    if (inner.size() >= 2u && inner.front() == '[' && inner.back() == ']') {
        inner = core::TrimAscii(inner.substr(1u, inner.size() - 2u));
    }
    std::vector<Str> items;
    while (!inner.empty()) {
        const usize comma = inner.find(',');
        const StrView piece = comma == StrView::npos ? inner : inner.substr(0u, comma);
        items.push_back(UnquoteToken(piece));
        if (comma == StrView::npos) break;
        inner = core::TrimAscii(inner.substr(comma + 1u));
    }
    return WriteSettingStringList(spec, out, std::move(items))
               ? true
               : SetError(out_error, std::format(R"(setting "{}" is read-only)", spec.id));
}

[[nodiscard]] bool ApplyParsedAssignment(const SettingSpec& spec, StrView trimmed, ClientSettings& out,
                                         Str* out_error) {
    switch (spec.kind) {
    case SettingKind::Bool: {
        const Opt<bool> value = ParseBoolToken(trimmed);
        if (!value) return SetError(out_error, std::format(R"(invalid boolean "{}" for "{}")", trimmed, spec.id));
        return WriteSettingBool(spec, out, *value)
                   ? true
                   : SetError(out_error, std::format(R"(setting "{}" is read-only)", spec.id));
    }
    case SettingKind::Choice:
        return ApplyChoiceText(spec, trimmed, out, out_error);
    case SettingKind::IntRange: {
        const Opt<i64> num = ParseStrictI64(trimmed);
        if (!num) return SetError(out_error, std::format(R"(expected integer for "{}" (got "{}"))", spec.id, trimmed));
        return WriteSettingInt(spec, out, NormalizeSettingInt(spec, *num))
                   ? true
                   : SetError(out_error, std::format(R"(setting "{}" is read-only)", spec.id));
    }
    case SettingKind::FloatRange:
        return ApplyFloatText(spec, trimmed, out, out_error);
    case SettingKind::String:
        return WriteSettingString(spec, out, UnquoteToken(trimmed))
                   ? true
                   : SetError(out_error, std::format(R"(setting "{}" is read-only)", spec.id));
    case SettingKind::StringList:
        return ApplyStringListText(spec, trimmed, out, out_error);
    }
    return SetError(out_error, std::format(R"(unsupported setting kind for "{}")", spec.id));
}

} // namespace internal

i32 NormalizeSettingInt(const SettingSpec& spec, i64 raw) noexcept {
    if (spec.int_normalizer == IntNormalizerKind::FrameLimit) {
        return internal::NormalizeFrameLimit(raw);
    }
    return core::ClampTo<i32>(raw, SettingHardIntMin(spec), SettingHardIntMax(spec));
}

Opt<i32> MatchChoiceToken(const SettingSpec& spec, StrView text) noexcept {
    const Str lower = core::ToLowerAscii(core::TrimAscii(text));
    for (const SettingChoice& opt : spec.choices) {
        if (opt.config_name == lower) return opt.value;
    }
    return std::nullopt;
}

Opt<i32> MatchChoiceValue(const SettingSpec& spec, i64 raw) noexcept {
    for (const SettingChoice& opt : spec.choices) {
        if (static_cast<i64>(opt.value) == raw) return opt.value;
    }
    return std::nullopt;
}

StrView ChoiceConfigName(const SettingSpec& spec, i32 value) noexcept {
    for (const SettingChoice& opt : spec.choices) {
        if (opt.value == value) return opt.config_name;
    }
    return {};
}

Opt<bool> ReadSettingBool(const SettingSpec& spec, const ClientSettings& settings) {
    if (const auto* acc = internal::FindBuiltinAccessor(spec.builtin_binding)) {
        return acc->get_bool != nullptr ? Opt<bool>{acc->get_bool(settings)} : std::nullopt;
    }
    if (spec.kind != SettingKind::Bool) return std::nullopt;
    if (const auto* stored = internal::FindDynamicValue(settings, spec.id)) {
        if (const auto* v = std::get_if<bool>(stored)) return *v;
    }
    if (const auto* def = std::get_if<bool>(&spec.default_value)) return *def;
    return false;
}

bool WriteSettingBool(const SettingSpec& spec, ClientSettings& settings, bool value) {
    if (const auto* acc = internal::FindBuiltinAccessor(spec.builtin_binding)) {
        if (acc->set_bool == nullptr) return false;
        acc->set_bool(settings, value);
        return true;
    }
    if (spec.kind != SettingKind::Bool) return false;
    internal::StoreDynamicValue(settings, spec.id, value);
    return true;
}

Opt<i32> ReadSettingInt(const SettingSpec& spec, const ClientSettings& settings) {
    if (const auto* acc = internal::FindBuiltinAccessor(spec.builtin_binding)) {
        return acc->get_int != nullptr ? Opt<i32>{acc->get_int(settings)} : std::nullopt;
    }
    if (spec.kind != SettingKind::IntRange && spec.kind != SettingKind::Choice) return std::nullopt;
    if (const auto* stored = internal::FindDynamicValue(settings, spec.id)) {
        if (const auto* v = std::get_if<i32>(stored)) return *v;
    }
    if (const auto* def = std::get_if<i32>(&spec.default_value)) return *def;
    if (spec.kind == SettingKind::Choice && !spec.choices.empty()) return spec.choices.front().value;
    return spec.int_min;
}

bool WriteSettingInt(const SettingSpec& spec, ClientSettings& settings, i32 value) {
    if (const auto* acc = internal::FindBuiltinAccessor(spec.builtin_binding)) {
        if (acc->set_int == nullptr) return false;
        acc->set_int(settings, value);
        return true;
    }
    if (spec.kind != SettingKind::IntRange && spec.kind != SettingKind::Choice) return false;
    internal::StoreDynamicValue(settings, spec.id, value);
    return true;
}

Opt<f32> ReadSettingFloat(const SettingSpec& spec, const ClientSettings& settings) {
    if (const auto* acc = internal::FindBuiltinAccessor(spec.builtin_binding)) {
        return acc->get_float != nullptr ? Opt<f32>{acc->get_float(settings)} : std::nullopt;
    }
    if (spec.kind != SettingKind::FloatRange) return std::nullopt;
    if (const auto* stored = internal::FindDynamicValue(settings, spec.id)) {
        if (const auto* v = std::get_if<f32>(stored)) return *v;
    }
    if (const auto* def = std::get_if<f32>(&spec.default_value)) return *def;
    return spec.float_min;
}

bool WriteSettingFloat(const SettingSpec& spec, ClientSettings& settings, f32 value) {
    if (const auto* acc = internal::FindBuiltinAccessor(spec.builtin_binding)) {
        if (acc->set_float == nullptr) return false;
        acc->set_float(settings, value);
        return true;
    }
    if (spec.kind != SettingKind::FloatRange) return false;
    internal::StoreDynamicValue(settings, spec.id, value);
    return true;
}

Opt<Str> ReadSettingString(const SettingSpec& spec, const ClientSettings& settings) {
    if (const auto* acc = internal::FindBuiltinAccessor(spec.builtin_binding)) {
        return acc->get_string != nullptr ? Opt<Str>{acc->get_string(settings)} : std::nullopt;
    }
    if (spec.kind != SettingKind::String) return std::nullopt;
    if (const auto* stored = internal::FindDynamicValue(settings, spec.id)) {
        if (const auto* v = std::get_if<Str>(stored)) return *v;
    }
    if (const auto* def = std::get_if<Str>(&spec.default_value)) return *def;
    return Str{};
}

bool WriteSettingString(const SettingSpec& spec, ClientSettings& settings, StrView value) {
    if (const auto* acc = internal::FindBuiltinAccessor(spec.builtin_binding)) {
        if (acc->set_string == nullptr) return false;
        acc->set_string(settings, value);
        return true;
    }
    if (spec.kind != SettingKind::String) return false;
    internal::StoreDynamicValue(settings, spec.id, Str{value});
    return true;
}

Opt<std::vector<Str>> ReadSettingStringList(const SettingSpec& spec, const ClientSettings& settings) {
    if (const auto* acc = internal::FindBuiltinAccessor(spec.builtin_binding)) {
        return acc->get_string_list != nullptr ? Opt<std::vector<Str>>{acc->get_string_list(settings)} : std::nullopt;
    }
    if (spec.kind != SettingKind::StringList) return std::nullopt;
    if (const auto* stored = internal::FindDynamicValue(settings, spec.id)) {
        if (const auto* v = std::get_if<std::vector<Str>>(stored)) return *v;
    }
    if (const auto* def = std::get_if<std::vector<Str>>(&spec.default_value)) return *def;
    return std::vector<Str>{};
}

bool WriteSettingStringList(const SettingSpec& spec, ClientSettings& settings, std::vector<Str> value) {
    if (const auto* acc = internal::FindBuiltinAccessor(spec.builtin_binding)) {
        if (acc->set_string_list == nullptr) return false;
        acc->set_string_list(settings, std::move(value));
        return true;
    }
    if (spec.kind != SettingKind::StringList) return false;
    internal::StoreDynamicValue(settings, spec.id, std::move(value));
    return true;
}

Span<const StrView> RetiredVideoKeys() noexcept {
    return internal::kRetiredVideoKeys;
}

bool IsRetiredSettingKey(StrView key) noexcept {
    constexpr StrView kVideoPrefix = "video.";
    constexpr StrView kAtmoPrefix = "display.atmosphere.";
    if (key.starts_with(kVideoPrefix)) {
        key.remove_prefix(kVideoPrefix.size());
    } else if (key.starts_with(kAtmoPrefix)) {
        key.remove_prefix(kAtmoPrefix.size());
    }
    return std::ranges::find(internal::kRetiredVideoKeys, key) != internal::kRetiredVideoKeys.end();
}

SettingsRegistry::SettingsRegistry(Span<const SettingSpec> initial_schema) {
    RegisterSchema(initial_schema);
}

SettingsRegistry SettingsRegistry::WithBuiltins() {
    return SettingsRegistry{BuiltinSettingSpecs()};
}

SettingSpec* SettingsRegistry::FindMutable(StrView id) noexcept {
    for (const auto& spec : m_owned_specs) {
        if (spec != nullptr && spec->id == id) return spec.get();
    }
    return nullptr;
}

void SettingsRegistry::RebuildSpecIndex() {
    m_specs.clear();
    m_specs.reserve(m_owned_specs.size());
    for (const auto& spec : m_owned_specs) {
        if (spec != nullptr) m_specs.push_back(spec.get());
    }
}

const SettingSpec* SettingsRegistry::Find(StrView id) const noexcept {
    for (const SettingSpec* spec : m_specs) {
        if (spec != nullptr && spec->id == id) return spec;
    }
    return nullptr;
}

const SettingSpec* SettingsRegistry::FindBySectionKey(StrView section, StrView key) const noexcept {
    for (const SettingSpec* spec : m_specs) {
        if (spec != nullptr && SettingConfigSection(*spec) == section && SettingConfigKey(*spec) == key) {
            return spec;
        }
    }
    return nullptr;
}

Span<const SettingSpec* const> SettingsRegistry::RegisteredSpecs() const noexcept {
    return m_specs;
}

bool SettingsRegistry::RegisterSpec(const SettingSpec& spec) {
    return RegisterOwnedSpec(spec, spec.owner_pack_id, spec.generation);
}

bool SettingsRegistry::RegisterOwnedSpec(SettingSpec spec, u32 owner_pack_id, u64 generation) {
    if (spec.id.empty()) return false;
    spec.owner_pack_id = owner_pack_id;
    spec.generation = generation;
    if (SettingSpec* existing = FindMutable(spec.id); existing != nullptr) {
        if (owner_pack_id != kBuiltinSettingOwnerPackId && existing->owner_pack_id == owner_pack_id &&
            generation > existing->generation) {
            *existing = std::move(spec);
            return true;
        }
        return false;
    }
    auto owned = std::make_unique<SettingSpec>(std::move(spec));
    const SettingSpec* raw_ptr = owned.get();
    m_owned_specs.push_back(std::move(owned));
    m_specs.push_back(raw_ptr);
    return true;
}

void SettingsRegistry::RegisterSchema(Span<const SettingSpec> specs) {
    for (const SettingSpec& spec : specs) {
        (void)RegisterSpec(spec);
    }
}

usize SettingsRegistry::RemoveByOwner(u32 owner_pack_id, u64 generation) {
    const usize removed = std::erase_if(m_owned_specs, [owner_pack_id, generation](const auto& spec) noexcept {
        return spec != nullptr && spec->owner_pack_id == owner_pack_id && spec->generation == generation;
    });
    if (removed > 0u) RebuildSpecIndex();
    (void)std::erase_if(m_observers, [owner_pack_id, generation](const Observer& obs) noexcept {
        return obs.owner_pack_id == owner_pack_id && obs.generation == generation;
    });
    return removed;
}

u64 SettingsRegistry::Subscribe(StrView prefix_or_id, SettingChangedCallback callback) {
    return SubscribeOwned(prefix_or_id, std::move(callback), kBuiltinSettingOwnerPackId, kBuiltinSettingGeneration);
}

u64 SettingsRegistry::SubscribeOwned(StrView prefix_or_id, SettingChangedCallback callback, u32 owner_pack_id,
                                     u64 generation) {
    if (!callback) return 0u;
    const u64 token = m_next_token++;
    m_observers.push_back(Observer{
        .token = token,
        .prefix_or_id = Str{prefix_or_id},
        .callback = std::move(callback),
        .owner_pack_id = owner_pack_id,
        .generation = generation,
    });
    return token;
}

void SettingsRegistry::Unsubscribe(u64 token) noexcept {
    std::erase_if(m_observers, [token](const Observer& obs) { return obs.token == token; });
}

void SettingsRegistry::NotifyChanged(StrView setting_id) const {
    const std::vector<Observer> snapshot = m_observers;
    for (const Observer& obs : snapshot) {
        if (obs.prefix_or_id.empty() || setting_id.starts_with(obs.prefix_or_id)) {
            obs.callback(setting_id);
        }
    }
}

bool SettingsRegistry::Apply(ClientSettings& settings, StrView assignment, Str* out_error) const {
    const usize eq = assignment.find('=');
    if (eq == StrView::npos) {
        return internal::SetError(out_error, std::format(R"(expected KEY=VALUE (got "{}"))", assignment));
    }
    const StrView key = core::TrimAscii(assignment.substr(0u, eq));
    if (IsRetiredSettingKey(key)) {
        return internal::SetError(out_error, std::format(R"(retired video setting "{}" is no longer supported)", key));
    }
    const SettingSpec* spec = Find(key);
    if (spec == nullptr) {
        return internal::SetError(out_error, std::format(R"(unknown setting "{}")", key));
    }
    const StrView trimmed_val = core::TrimAscii(assignment.substr(eq + 1u));
    if (!internal::ApplyParsedAssignment(*spec, trimmed_val, settings, out_error)) {
        return false;
    }
    NotifyChanged(spec->id);
    return true;
}

namespace internal {

[[nodiscard]] DynamicSettingValue NormalizeDefaultForSpec(const SettingSpec& spec, const DynamicSettingValue& raw) {
    switch (spec.kind) {
    case SettingKind::Bool:
        if (const auto* b = std::get_if<bool>(&raw)) return *b;
        return false;
    case SettingKind::IntRange: {
        const i64 val = std::get_if<i32>(&raw) != nullptr ? static_cast<i64>(*std::get_if<i32>(&raw))
                                                          : static_cast<i64>(spec.int_min);
        return NormalizeSettingInt(spec, val);
    }
    case SettingKind::FloatRange: {
        const f32 val = std::get_if<f32>(&raw) != nullptr ? *std::get_if<f32>(&raw) : spec.float_min;
        return std::isfinite(val) ? std::clamp(val, spec.float_min, spec.float_max) : spec.float_min;
    }
    case SettingKind::Choice:
        if (const auto* i = std::get_if<i32>(&raw)) {
            if (const Opt<i32> matched = MatchChoiceValue(spec, static_cast<i64>(*i))) return *matched;
        }
        if (const auto* s = std::get_if<Str>(&raw)) {
            if (const Opt<i32> matched = MatchChoiceToken(spec, *s)) return *matched;
        }
        return spec.choices.empty() ? i32{0} : spec.choices.front().value;
    case SettingKind::String:
        if (const auto* s = std::get_if<Str>(&raw)) return *s;
        return Str{};
    case SettingKind::StringList:
        if (const auto* sv = std::get_if<std::vector<Str>>(&raw)) return *sv;
        return std::vector<Str>{};
    }
    return std::monostate{};
}

[[nodiscard]] bool BuildModSettingSpec(StrView owner_pack, u32 owner_pack_id, u64 generation,
                                       const ModSettingDescriptor& desc, SettingSpec& out) {
    if (desc.key.empty()) return false;
    if (desc.kind == SettingKind::IntRange && desc.min_int > desc.max_int) return false;
    if (desc.kind == SettingKind::FloatRange &&
        (!std::isfinite(desc.min_float) || !std::isfinite(desc.max_float) || desc.min_float > desc.max_float)) {
        return false;
    }
    if (desc.kind == SettingKind::Choice && desc.allowed_values.empty()) return false;

    SettingSpec spec{};
    if (!desc.section.empty()) {
        spec.section = desc.section;
        spec.key = desc.key;
        spec.id = desc.section + "." + desc.key;
    } else if (const usize dot = desc.key.find('.'); dot != StrView::npos) {
        spec.id = desc.key;
        spec.section = desc.key.substr(0u, dot);
        spec.key = desc.key.substr(dot + 1u);
    } else {
        spec.section = Str{owner_pack};
        spec.key = desc.key;
        spec.id = Str{owner_pack} + "." + desc.key;
    }
    if (spec.id.empty() || spec.key.empty()) return false;

    spec.kind = desc.kind;
    spec.label = desc.label;
    spec.help = desc.help;
    spec.int_min = desc.min_int;
    spec.int_max = desc.max_int;
    spec.int_step = std::max(1, desc.step_int);
    spec.float_min = desc.min_float;
    spec.float_max = desc.max_float;
    spec.float_step = (std::isfinite(desc.step_float) && desc.step_float > 0.0f) ? desc.step_float : kDefaultFloatStep;
    spec.choices = desc.allowed_values;
    spec.default_value = NormalizeDefaultForSpec(spec, desc.default_value);
    spec.owner_pack_id = owner_pack_id;
    spec.generation = generation;
    out = std::move(spec);
    return true;
}

[[nodiscard]] bool BuildModSettingSpecs(StrView owner_pack, u32 owner_pack_id, u64 generation,
                                        Span<const ModSettingDescriptor> specs, const SettingsRegistry& registry,
                                        std::vector<SettingSpec>& out) {
    out.clear();
    out.reserve(specs.size());
    for (const ModSettingDescriptor& desc : specs) {
        SettingSpec spec{};
        if (!BuildModSettingSpec(owner_pack, owner_pack_id, generation, desc, spec)) return false;
        if (std::ranges::find(out, spec.id, &SettingSpec::id) != out.end()) return false;
        if (const SettingSpec* existing = registry.Find(spec.id);
            existing != nullptr && existing->owner_pack_id != owner_pack_id) {
            return false;
        }
        out.push_back(std::move(spec));
    }
    return true;
}

[[nodiscard]] DynamicSettingValue CoerceUnknownToml(const SettingSpec& spec, const UnknownTomlValue& raw) {
    switch (spec.kind) {
    case SettingKind::Bool:
        if (const auto* b = std::get_if<bool>(&raw)) return *b;
        break;
    case SettingKind::IntRange:
        if (const auto* i = std::get_if<i64>(&raw)) return NormalizeSettingInt(spec, *i);
        break;
    case SettingKind::FloatRange:
        if (const auto* f = std::get_if<f64>(&raw); f != nullptr && std::isfinite(*f)) {
            return std::clamp(static_cast<f32>(*f), spec.float_min, spec.float_max);
        }
        if (const auto* i = std::get_if<i64>(&raw)) {
            return std::clamp(static_cast<f32>(*i), spec.float_min, spec.float_max);
        }
        break;
    case SettingKind::Choice:
        if (const auto* i = std::get_if<i64>(&raw)) {
            if (const Opt<i32> matched = MatchChoiceValue(spec, *i)) return *matched;
        }
        if (const auto* s = std::get_if<Str>(&raw)) {
            if (const Opt<i32> matched = MatchChoiceToken(spec, *s)) return *matched;
        }
        break;
    case SettingKind::String:
        if (const auto* s = std::get_if<Str>(&raw)) return *s;
        break;
    case SettingKind::StringList:
        if (const auto* sv = std::get_if<std::vector<Str>>(&raw)) return *sv;
        break;
    }
    return NormalizeDefaultForSpec(spec, spec.default_value);
}

void ReconcileDynamicSettingValue(const SettingSpec& spec, ClientSettings& settings) {
    const auto dyn_it = std::ranges::find(settings.dynamic_values, spec.id, &DynamicSettingEntry::id);
    if (dyn_it != settings.dynamic_values.end()) {
        dyn_it->value = NormalizeDefaultForSpec(spec, dyn_it->value);
        return;
    }
    const StrView section = SettingConfigSection(spec);
    const StrView key = SettingConfigKey(spec);
    const auto unk_it =
        std::ranges::find_if(settings.preserved_unknown_toml, [section, key](const UnknownTomlEntry& e) {
            return e.section == section && e.key == key;
        });
    if (unk_it == settings.preserved_unknown_toml.end()) return;
    StoreDynamicValue(settings, spec.id, CoerceUnknownToml(spec, unk_it->value));
    settings.preserved_unknown_toml.erase(unk_it);
}

} // namespace internal

bool SettingsRegistry::SyncOwnedModSettings(StrView owner_pack, u64 generation, Span<const ModSettingDescriptor> specs,
                                            ClientSettings* settings) {
    if (owner_pack.empty()) return false;
    const u32 owner_pack_id = SettingOwnerPackId(owner_pack);

    std::vector<SettingSpec> built;
    if (!internal::BuildModSettingSpecs(owner_pack, owner_pack_id, generation, specs, *this, built)) {
        return false;
    }

    std::vector<u64> existing_generations;
    for (const auto& spec : m_owned_specs) {
        if (spec == nullptr || spec->owner_pack_id != owner_pack_id) continue;
        if (std::ranges::find(existing_generations, spec->generation) == existing_generations.end()) {
            existing_generations.push_back(spec->generation);
        }
    }
    for (const u64 old_gen : existing_generations) {
        (void)RemoveByOwner(owner_pack_id, old_gen);
    }

    for (SettingSpec& spec : built) {
        (void)RegisterOwnedSpec(std::move(spec), owner_pack_id, generation);
    }

    if (settings != nullptr) {
        for (const SettingSpec* spec : m_specs) {
            if (spec != nullptr && spec->owner_pack_id == owner_pack_id && spec->generation == generation) {
                internal::ReconcileDynamicSettingValue(*spec, *settings);
            }
        }
    }
    return true;
}

Span<const SettingSpec> BuiltinSettingSpecs() noexcept {
    return internal::GetBuiltinTables().specs;
}

ISettingsRegistry& DefaultSettingsRegistry() noexcept {
    static SettingsRegistry s_registry = SettingsRegistry::WithBuiltins();
    return s_registry;
}

} // namespace client::settings
