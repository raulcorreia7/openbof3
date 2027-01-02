#include "settings_internal.hpp"

#include <algorithm>
#include <array>
#include <type_traits>
#include <utility>
#include <vector>

namespace client::settings {
namespace {

struct BuiltinChoiceDef {
    StrView config_name{};
    StrView label{};
    i32 value = 0;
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
    internal::BuiltinAccessor accessor{};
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

template <auto Slice> struct SliceRow {
    template <auto M> static constexpr BuiltinDef Bool(StrView id) noexcept {
        BuiltinDef d{.id = id, .kind = SettingKind::Bool};
        d.accessor.get_bool = [](const ClientSettings& s) -> bool { return (s.*Slice).*M; };
        d.accessor.set_bool = [](ClientSettings& s, bool v) { (s.*Slice).*M = v; };
        return d;
    }
    template <auto M>
    static constexpr BuiltinDef Int(StrView id, i32 min_v, i32 max_v,
                                    IntNormalizerKind norm = IntNormalizerKind::Clamp) noexcept {
        BuiltinDef d{
            .id = id, .kind = SettingKind::IntRange, .int_min = min_v, .int_max = max_v, .int_normalizer = norm};
        d.accessor.get_int = [](const ClientSettings& s) -> i32 { return static_cast<i32>((s.*Slice).*M); };
        d.accessor.set_int = [](ClientSettings& s, i32 v) {
            (s.*Slice).*M = static_cast<std::remove_cvref_t<decltype((s.*Slice).*M)>>(v);
        };
        return d;
    }
    template <auto M>
    static constexpr BuiltinDef Choice(StrView id, Span<const BuiltinChoiceDef> choices, bool hard = false,
                                       i64 hmin = 0, i64 hmax = 0) noexcept {
        BuiltinDef d{.id = id,
                     .kind = SettingKind::Choice,
                     .has_hard_int_bounds = hard,
                     .hard_int_min = hmin,
                     .hard_int_max = hmax,
                     .choices = choices};
        d.accessor.get_int = [](const ClientSettings& s) -> i32 { return static_cast<i32>((s.*Slice).*M); };
        d.accessor.set_int = [](ClientSettings& s, i32 v) {
            (s.*Slice).*M = static_cast<std::remove_cvref_t<decltype((s.*Slice).*M)>>(v);
        };
        return d;
    }
    template <auto M> static constexpr BuiltinDef Float(StrView id, f32 min_v, f32 max_v) noexcept {
        BuiltinDef d{.id = id, .kind = SettingKind::FloatRange, .float_min = min_v, .float_max = max_v};
        d.accessor.get_float = [](const ClientSettings& s) -> f32 { return (s.*Slice).*M; };
        d.accessor.set_float = [](ClientSettings& s, f32 v) { (s.*Slice).*M = v; };
        return d;
    }
    template <auto M> static constexpr BuiltinDef String(StrView id) noexcept {
        BuiltinDef d{.id = id, .kind = SettingKind::String};
        d.accessor.get_string = [](const ClientSettings& s) -> Str { return (s.*Slice).*M; };
        d.accessor.set_string = [](ClientSettings& s, StrView v) { (s.*Slice).*M = Str{v}; };
        return d;
    }
    template <auto M> static constexpr BuiltinDef StringList(StrView id) noexcept {
        BuiltinDef d{.id = id, .kind = SettingKind::StringList};
        d.accessor.get_string_list = [](const ClientSettings& s) -> std::vector<Str> { return (s.*Slice).*M; };
        d.accessor.set_string_list = [](ClientSettings& s, std::vector<Str> v) { (s.*Slice).*M = std::move(v); };
        return d;
    }
};

using V = SliceRow<&ClientSettings::video>;
using A = SliceRow<&ClientSettings::audio>;
using G = SliceRow<&ClientSettings::gameplay>;
using U = SliceRow<&ClientSettings::ui>;
using M = SliceRow<&ClientSettings::mods>;
using S = SliceRow<&ClientSettings::assist>;
using D = SliceRow<&ClientSettings::debug>;

constexpr std::array<BuiltinDef, 71u> kVideoSpecs = {{
    V::Choice<&VideoSettings::internal_res>("video.internal_res", kInternalResChoices, true, 0,
                                            static_cast<i64>(kMaxInternalResSetting)),
    V::Int<&VideoSettings::window_width>("video.window_width", 0, static_cast<i32>(kMaxWindowDimension)),
    V::Int<&VideoSettings::window_height>("video.window_height", 0, static_cast<i32>(kMaxWindowDimension)),
    V::Bool<&VideoSettings::fullscreen>("video.fullscreen"),
    V::Choice<&VideoSettings::aspect_mode>("video.aspect_mode", kAspectChoices),
    V::Choice<&VideoSettings::widescreen_mode>("video.widescreen_mode", kWidescreenChoices),
    V::Bool<&VideoSettings::linear_filter>("video.linear_filter"),
    V::Int<&VideoSettings::present_shader>("video.present_shader", 0, kMaxPresentShader),
    V::Int<&VideoSettings::tex_3d_filter>("video.tex_3d_filter", 0, kMaxTex3dFilter),
    V::Int<&VideoSettings::pixel_art_smoothing>("video.pixel_art_smoothing", 0, kMaxPixelArtSmoothing),
    V::Int<&VideoSettings::occlusion_reveal>("video.occlusion_reveal", 0, kMaxOcclusionReveal),
    V::Int<&VideoSettings::occlusion_reveal_strength>("video.occlusion_reveal_strength", 0, kMaxOcclusionRevealPct),
    V::Int<&VideoSettings::occlusion_reveal_softness>("video.occlusion_reveal_softness", 0, kMaxOcclusionRevealPct),
    V::Int<&VideoSettings::texture_scale>("video.texture_scale", 0, kMaxTextureScale),
    V::Int<&VideoSettings::texture_policy>("video.texture_policy", 0, kMaxTexturePolicy),
    V::Int<&VideoSettings::aa_mode>("video.aa_mode", 0, kMaxAaMode),
    V::Int<&VideoSettings::dither_mode>("video.dither_mode", 0, kMaxDitherMode),
    V::Bool<&VideoSettings::color_24bit>("video.color_24bit"),
    V::Bool<&VideoSettings::chroma_smooth>("video.chroma_smooth"),
    V::Choice<&VideoSettings::hdr_mode>("video.hdr_mode", kHdrChoices),
    V::Int<&VideoSettings::hdr_peak_nits>("video.hdr_peak_nits", kMinHdrPeakNits, kMaxHdrPeakNits),
    V::Int<&VideoSettings::hdr_paper_white_nits>("video.hdr_paper_white_nits", kMinHdrPaperWhiteNits,
                                                 kMaxHdrPaperWhiteNits),
    V::Choice<&VideoSettings::tonemap_mode>("video.tonemap_mode", kTonemapChoices),
    V::Choice<&VideoSettings::post_aa_mode>("video.post_aa_mode", kPostAaChoices),
    V::Int<&VideoSettings::display_effect>("video.display_effect", 0, kMaxDisplayEffect),
    V::Int<&VideoSettings::cas_sharpness>("video.cas_sharpness", 0, kMaxCasSharpness),
    V::Choice<&VideoSettings::radiance_cascades>("video.radiance_cascades", kQualityChoices),
    V::Bool<&VideoSettings::radiance_all_lighting>("video.radiance_all_lighting"),
    V::Bool<&VideoSettings::diorama_details>("video.diorama_details"),
    V::Bool<&VideoSettings::reduced_motion>("video.reduced_motion"),
    V::Choice<&VideoSettings::soft_shadows>("video.soft_shadows", kQualityChoices),
    V::Int<&VideoSettings::light_intensity>("video.light_intensity", kMinLightIntensity, kMaxLightIntensity),
    V::Int<&VideoSettings::light_reach>("video.light_reach", kMinLightReach, kMaxLightReach),
    V::Int<&VideoSettings::shadow_strength>("video.shadow_strength", kMinShadowStrength, kMaxShadowStrength),
    V::Int<&VideoSettings::base_light>("video.base_light", kMinBaseLight, kMaxBaseLight),
    V::Bool<&VideoSettings::modern_lighting>("video.modern_lighting"),
    V::Bool<&VideoSettings::modern_shadows>("video.modern_shadows"),
    V::Bool<&VideoSettings::hide_painted_shadows>("video.hide_painted_shadows"),
    V::Bool<&VideoSettings::wide_boss_framing>("video.wide_boss_framing"),
    V::Int<&VideoSettings::look_preset>("video.look_preset", 0, kMaxLookPreset),
    V::Int<&VideoSettings::scene_preset>("video.scene_preset", 0, kMaxScenePreset),
    V::Choice<&VideoSettings::ambient_occlusion>("video.ambient_occlusion", kQualityChoices),
    V::Choice<&VideoSettings::rim_lighting>("video.rim_lighting", kEffectTierChoices),
    V::Choice<&VideoSettings::bloom>("video.bloom", kEffectTierChoices),
    V::Choice<&VideoSettings::contact_shadows>("video.contact_shadows", kEffectTierChoices),
    V::Choice<&VideoSettings::pbr_micro_relief>("video.pbr_micro_relief", kEffectTierChoices),
    V::Choice<&VideoSettings::pbr_shading>("video.pbr_shading", kEffectTierChoices),
    V::Choice<&VideoSettings::ambient_particles>("video.ambient_particles", kEffectTierChoices),
    V::Bool<&VideoSettings::area_atmospheres>("video.area_atmospheres"),
    V::Choice<&VideoSettings::water_effects>("video.water_effects", kEffectTierChoices),
    V::Int<&VideoSettings::day_night_cycle>("video.day_night_cycle", 0, kMaxClockMode),
    V::Int<&VideoSettings::weather>("video.weather", 0, kMaxWeatherMode),
    V::Int<&VideoSettings::color_grade>("video.color_grade", 0, kMaxColorGradeMode),
    V::Choice<&VideoSettings::depth_fog>("video.depth_fog", kEffectTierChoices),
    V::Choice<&VideoSettings::scene_detail>("video.scene_detail", kEffectTierChoices),
    V::Choice<&VideoSettings::surface_sheen>("video.surface_sheen", kEffectTierChoices),
    V::Choice<&VideoSettings::depth_of_field>("video.depth_of_field", kEffectTierChoices),
    V::Choice<&VideoSettings::battle_modern_fx>("video.battle_modern_fx", kEffectTierChoices),
    V::Choice<&VideoSettings::combat_particles>("video.combat_particles", kEffectTierChoices),
    V::Choice<&VideoSettings::spell_impact_fx>("video.spell_impact_fx", kEffectTierChoices),
    V::Choice<&VideoSettings::spell_particles>("video.spell_particles", kEffectTierChoices),
    V::Choice<&VideoSettings::status_aura_fx>("video.status_aura_fx", kEffectTierChoices),
    V::Int<&VideoSettings::experimental_pbr_mode>("video.experimental_pbr_mode", 0, kMaxEffectTier),
    V::Int<&VideoSettings::experimental_shadow_mode>("video.experimental_shadow_mode", 0, kMaxEffectTier),
    V::Int<&VideoSettings::experimental_spell_aura_mode>("video.experimental_spell_aura_mode", 0, kMaxEffectTier),
    V::Choice<&VideoSettings::vsync_mode>("video.vsync_mode", kVsyncChoices),
    V::Int<&VideoSettings::frame_limit>("video.frame_limit", kFrameLimitUnlimited, kMaxExplicitFrameLimitFps,
                                        IntNormalizerKind::FrameLimit),
    V::Bool<&VideoSettings::decoupled_render>("video.decoupled_render"),
    V::Bool<&VideoSettings::precise_geometry>("video.precise_geometry"),
    V::Bool<&VideoSettings::camera_lock>("video.camera_lock"),
    V::Choice<&VideoSettings::motion_interpolation>("video.motion_interpolation", kMotionChoices),
}};

constexpr std::array<BuiltinDef, 14u> kAudioSpecs = {{
    A::Float<&AudioSettings::volume>("audio.volume", kMinAudioVolume, kMaxAudioVolume),
    A::Float<&AudioSettings::music_volume>("audio.music_volume", kMinAudioVolume, kMaxAudioVolume),
    A::Float<&AudioSettings::sfx_volume>("audio.sfx_volume", kMinAudioVolume, kMaxAudioVolume),
    A::Choice<&AudioSettings::audio_latency_mode>("audio.audio_latency_mode", kAudioLatencyChoices),
    A::Bool<&AudioSettings::audio_low_pass>("audio.audio_low_pass"),
    A::Int<&AudioSettings::audio_character>("audio.audio_character", 0, kMaxAudioCharacter),
    A::Int<&AudioSettings::audio_voice_interpolation>("audio.audio_voice_interpolation", 0, kMaxVoiceInterpolation),
    A::Int<&AudioSettings::audio_mix_quality>("audio.audio_mix_quality", 0, kMaxMixQuality),
    A::Float<&AudioSettings::audio_stereo_width>("audio.audio_stereo_width", kMinStereoWidth, kMaxStereoWidth),
    A::Bool<&AudioSettings::muted>("audio.muted"),
    A::Bool<&AudioSettings::mute_output>("audio.mute_output"),
    A::Bool<&AudioSettings::mute_on_focus_loss>("audio.mute_on_focus_loss"),
    A::Bool<&AudioSettings::pause_on_focus_loss>("audio.pause_on_focus_loss"),
    A::String<&AudioSettings::audio_device>("audio.audio_device"),
}};

constexpr auto kGameplaySpecs = std::to_array<BuiltinDef>({
    G::Int<&GameplaySettings::fast_forward_speed>("gameplay.fast_forward_speed", 0,
                                                  static_cast<i32>(kMaxFastForwardSpeed)),
    G::Bool<&GameplaySettings::fast_forward_toggle>("gameplay.fast_forward_toggle"),
    G::Bool<&GameplaySettings::battle_fast_forward>("gameplay.battle_fast_forward"),
    G::Choice<&GameplaySettings::fast_forward_audio>("gameplay.fast_forward_audio", kFastForwardAudioChoices),
    G::Bool<&GameplaySettings::rewind_enabled>("gameplay.rewind_enabled"),
    G::Int<&GameplaySettings::rewind_memory_mb>("gameplay.rewind_memory_mb", kMinRewindMemoryMb, kMaxRewindMemoryMb),
    G::Int<&GameplaySettings::glyph_style>("gameplay.glyph_style", 0, kMaxGlyphStyle),
    G::Int<&GameplaySettings::vibration_strength>("gameplay.vibration_strength", 0, kMaxVibrationStrength),
    G::Bool<&GameplaySettings::vibration_combat>("gameplay.vibration_combat"),
    G::Bool<&GameplaySettings::vibration_field>("gameplay.vibration_field"),
    G::Bool<&GameplaySettings::vibration_ui>("gameplay.vibration_ui"),
    G::Int<&GameplaySettings::screen_shake>("gameplay.screen_shake", 0, kMaxScreenShake),
    G::Bool<&GameplaySettings::feedback_audio_ducking>("gameplay.feedback_audio_ducking"),
    G::Bool<&GameplaySettings::turbo_confirm>("gameplay.turbo_confirm"),
    G::Int<&GameplaySettings::touch_opacity>("gameplay.touch_opacity", 0, kMaxTouchOpacity),
    G::Int<&GameplaySettings::touch_scale>("gameplay.touch_scale", kMinTouchScale, kMaxTouchScale),
    G::Int<&GameplaySettings::touch_layout>("gameplay.touch_layout", 0, kMaxTouchLayout),
    G::Int<&GameplaySettings::touch_stick_mode>("gameplay.touch_stick_mode", 0, kMaxTouchStickMode),
    G::Bool<&GameplaySettings::touch_haptics>("gameplay.touch_haptics"),
    G::Bool<&GameplaySettings::touch_auto_dim>("gameplay.touch_auto_dim"),
    G::Bool<&GameplaySettings::classic_controls>("gameplay.classic_controls"),
    G::Bool<&GameplaySettings::swap_confirm_cancel>("gameplay.swap_confirm_cancel"),
    G::Bool<&GameplaySettings::input_display>("gameplay.input_display"),
    G::Bool<&GameplaySettings::info_panel>("gameplay.info_panel"),
    G::Bool<&GameplaySettings::suspend_on_quit>("gameplay.suspend_on_quit"),
    G::Bool<&GameplaySettings::auto_save_area>("gameplay.auto_save_area"),
    G::Bool<&GameplaySettings::skip_logo>("gameplay.skip_logo"),
    G::Int<&GameplaySettings::opening_movie_tier>("gameplay.opening_movie_tier", 0, kMaxOpeningMovieTier),
    G::Bool<&GameplaySettings::title_settings_shortcut>("gameplay.title_settings_shortcut"),
    G::Int<&GameplaySettings::crash_backup_minutes>("gameplay.crash_backup_minutes", kMinCrashBackupMinutes,
                                                    kMaxCrashBackupMinutes),
    G::Bool<&GameplaySettings::fast_load>("gameplay.fast_load"),
    G::Bool<&GameplaySettings::loading_turbo>("gameplay.loading_turbo"),
    G::Bool<&GameplaySettings::asset_cache>("gameplay.asset_cache"),
    G::Bool<&GameplaySettings::async_texture_decode>("gameplay.async_texture_decode"),
    G::Bool<&GameplaySettings::async_rewind>("gameplay.async_rewind"),
    G::Int<&GameplaySettings::message_speed>("gameplay.message_speed", kInstantMessageSpeed, kMaxMessageSpeed),
    G::Bool<&GameplaySettings::quick_title>("gameplay.quick_title"),
    G::Choice<&GameplaySettings::rng_mode>("gameplay.rng_mode", kRngChoices),
    G::Bool<&GameplaySettings::intro_fade>("gameplay.intro_fade"),
    G::String<&GameplaySettings::save_slot1>("gameplay.save_slot1"),
    G::String<&GameplaySettings::save_slot2>("gameplay.save_slot2"),
});

constexpr std::array<BuiltinChoiceDef, 3u> kMenuBackends = {{
    {"auto", "Auto", static_cast<i32>(MenuBackend::Auto)},
    {"classic", "Classic", static_cast<i32>(MenuBackend::Classic)},
    {"modern", "Modern", static_cast<i32>(MenuBackend::Modern)},
}};
constexpr auto kUiSpecs = std::to_array<BuiltinDef>({
    U::Choice<&UiSettings::menu_backend>("ui.menu_backend", kMenuBackends),
    U::Bool<&UiSettings::neutral_theme>("ui.neutral_theme"),
    U::Bool<&UiSettings::high_contrast>("ui.high_contrast"),
    U::Bool<&UiSettings::safe_clamp_16x9>("ui.safe_clamp_16x9"),
    U::Bool<&UiSettings::flash_reduction>("ui.flash_reduction"),
    U::Choice<&UiSettings::metrics_hud_mode>("ui.metrics_hud_mode", kMetricsHudChoices),
    U::Int<&UiSettings::hud_opacity>("ui.hud_opacity", kMinHudOpacity, kMaxHudOpacity),
    U::Int<&UiSettings::hud_corner>("ui.hud_corner", 0, kMaxHudCorner),
    U::Int<&UiSettings::ui_font>("ui.ui_font", 0, kMaxUiFont),
    U::Int<&UiSettings::ui_scale_percent>("ui.ui_scale_percent", kMinUiScalePercent, kMaxUiScalePercent),
    U::Int<&UiSettings::ui_font_scale>("ui.ui_font_scale", kMinUiFontScale, kMaxUiFontScale),
    U::Int<&UiSettings::ui_scale_x>("ui.ui_scale_x", kMinUiAxisScale, kMaxUiAxisScale),
    U::Int<&UiSettings::ui_scale_y>("ui.ui_scale_y", kMinUiAxisScale, kMaxUiAxisScale),
});

constexpr std::array<BuiltinDef, 24u> kModSpecs = {{
    M::Bool<&ModSettings::achievements_enabled>("mods.achievements_enabled"),
    M::Bool<&ModSettings::achievements_hardcore>("mods.achievements_hardcore"),
    M::Bool<&ModSettings::achievements_notifications>("mods.achievements_notifications"),
    M::String<&ModSettings::achievements_username>("mods.achievements_username"),
    M::Bool<&ModSettings::update_check_automatically>("mods.update_check_automatically"),
    M::String<&ModSettings::update_skip_version>("mods.update_skip_version"),
    M::String<&ModSettings::update_channel>("mods.update_channel"),
    M::String<&ModSettings::update_target>("mods.update_target"),
    M::String<&ModSettings::update_repository>("mods.update_repository"),
    M::String<&ModSettings::update_feed_url>("mods.update_feed_url"),
    M::String<&ModSettings::update_download_base>("mods.update_download_base"),
    M::Bool<&ModSettings::update_allow_custom_source>("mods.update_allow_custom_source"),
    M::Bool<&ModSettings::update_prompt_enabled>("mods.update_prompt_enabled"),
    M::Bool<&ModSettings::update_auto_apply>("mods.update_auto_apply"),
    M::Bool<&ModSettings::update_show_changelog>("mods.update_show_changelog"),
    M::Int<&ModSettings::update_prompt_timeout_seconds>("mods.update_prompt_timeout_seconds", 0,
                                                        kMaxUpdatePromptTimeoutSeconds),
    M::Int<&ModSettings::update_check_frequency_hours>("mods.update_check_frequency_hours", 0,
                                                       kMaxUpdateCheckFrequencyHours),
    M::Bool<&ModSettings::content_enabled>("mods.content_enabled"),
    M::Bool<&ModSettings::content_auto_update>("mods.content_auto_update"),
    M::Bool<&ModSettings::content_allow_custom_source>("mods.content_allow_custom_source"),
    M::String<&ModSettings::content_manifest_url>("mods.content_manifest_url"),
    M::String<&ModSettings::content_manifest_file>("mods.content_manifest_file"),
    M::Bool<&ModSettings::allow_native_mods>("mods.allow_native_mods"),
    M::StringList<&ModSettings::mod_catalog_urls>("mods.mod_catalog_urls"),
}};

constexpr std::array<BuiltinDef, 45u> kAssistSpecs = {{
    S::Bool<&AssistSettings::no_random_encounters>("assist.no_random_encounters"),
    S::Bool<&AssistSettings::fast_run>("assist.fast_run"),
    S::Int<&AssistSettings::fast_run_speed>("assist.fast_run_speed", kMinFastRunSpeedPercent, kMaxFastRunSpeedPercent),
    S::Int<&AssistSettings::leveling_speed>("assist.leveling_speed", kMinLevelingSpeedPercent,
                                            kMaxLevelingSpeedPercent),
    S::Int<&AssistSettings::currency_multiplier>("assist.currency_multiplier", kMinAssistMultiplier,
                                                 kMaxAssistMultiplier),
    S::Int<&AssistSettings::drop_rate_multiplier>("assist.drop_rate_multiplier", kMinAssistMultiplier,
                                                  kMaxAssistMultiplier),
    S::Int<&AssistSettings::item_multiplier>("assist.item_multiplier", kMinAssistMultiplier, kMaxAssistMultiplier),
    S::Int<&AssistSettings::encounter_rate>("assist.encounter_rate", kMinEncounterRatePercent,
                                            kMaxEncounterRatePercent),
    S::Int<&AssistSettings::bench_exp_percent>("assist.bench_exp_percent", kMinBenchExpPercent, kMaxBenchExpPercent),
    S::Int<&AssistSettings::learn_rate_mode>("assist.learn_rate_mode", 0, kMaxRateMode),
    S::Int<&AssistSettings::steal_rate_mode>("assist.steal_rate_mode", 0, kMaxRateMode),
    S::Int<&AssistSettings::escape_rate_mode>("assist.escape_rate_mode", 0, kMaxRateMode),
    S::Int<&AssistSettings::learn_rate_percent>("assist.learn_rate_percent", kMinRatePercent, kMaxRatePercent),
    S::Int<&AssistSettings::steal_rate_percent>("assist.steal_rate_percent", kMinRatePercent, kMaxRatePercent),
    S::Int<&AssistSettings::escape_rate_percent>("assist.escape_rate_percent", kMinRatePercent, kMaxRatePercent),
    S::Int<&AssistSettings::scaling_curve>("assist.scaling_curve", 0, kMaxScalingCurve),
    S::Int<&AssistSettings::enemy_pack_scaling>("assist.enemy_pack_scaling", 0, kMaxEnemyPackScaling),
    S::Int<&AssistSettings::boss_scaling_mode>("assist.boss_scaling_mode", 0, kMaxBossScalingMode),
    S::Int<&AssistSettings::max_level>("assist.max_level", kMinMaxLevel, kUnlockedMaxLevel),
    S::Int<&AssistSettings::post_battle_recovery>("assist.post_battle_recovery", 0, kMaxRecoveryMode),
    S::Int<&AssistSettings::battle_regen_percent>("assist.battle_regen_percent", 0, kMaxBattleRegenPercent),
    S::Int<&AssistSettings::magic_int_scaling>("assist.magic_int_scaling", kMinCombatScalingPercent,
                                               kMaxCombatScalingPercent),
    S::Int<&AssistSettings::healing_int_scaling>("assist.healing_int_scaling", kMinCombatScalingPercent,
                                                 kMaxCombatScalingPercent),
    S::Int<&AssistSettings::skill_pwr_scaling>("assist.skill_pwr_scaling", kMinCombatScalingPercent,
                                               kMaxCombatScalingPercent),
    S::Int<&AssistSettings::crit_agi_scaling>("assist.crit_agi_scaling", kMinCombatScalingPercent,
                                              kMaxCombatScalingPercent),
    S::Int<&AssistSettings::turn_speed_scaling>("assist.turn_speed_scaling", kMinCombatScalingPercent,
                                                kMaxCombatScalingPercent),
    S::Int<&AssistSettings::spell_crit_percent>("assist.spell_crit_percent", 0, kMaxSpellCritPercent),
    S::Int<&AssistSettings::difficulty_scaling_mode>("assist.difficulty_scaling_mode", 0, kMaxDifficultyMode),
    S::Int<&AssistSettings::enemy_level_scaling>("assist.enemy_level_scaling", 0, kMaxEnemyLevelScaling),
    S::Int<&AssistSettings::enemy_level_offset>("assist.enemy_level_offset", kMinLevelOffset, kMaxLevelOffset),
    S::Int<&AssistSettings::enemy_level_target>("assist.enemy_level_target", 0, kUnlockedMaxLevel),
    S::Int<&AssistSettings::world_tier>("assist.world_tier", 0, kMaxWorldTier),
    S::Int<&AssistSettings::adaptive_director>("assist.adaptive_director", 0, kMaxDirectorMode),
    S::Int<&AssistSettings::field_step_regen>("assist.field_step_regen", 0, kMaxRegenMode),
    S::Int<&AssistSettings::field_step_regen_percent>("assist.field_step_regen_percent", kMinRegenPercent,
                                                      kMaxRegenPercent),
    S::Int<&AssistSettings::ap_cost_percent>("assist.ap_cost_percent", kMinApCostPercent, kMaxApCostPercent),
    S::Int<&AssistSettings::shop_buy_percent>("assist.shop_buy_percent", kMinShopPricePercent, kMaxShopPricePercent),
    S::Int<&AssistSettings::shop_sell_percent>("assist.shop_sell_percent", kMinShopPricePercent, kMaxShopPricePercent),
    S::Bool<&AssistSettings::always_run>("assist.always_run"),
    S::Bool<&AssistSettings::always_sort>("assist.always_sort"),
    S::Bool<&AssistSettings::second_wind>("assist.second_wind"),
    S::Bool<&AssistSettings::shared_training>("assist.shared_training"),
    S::Bool<&AssistSettings::uncapped_damage>("assist.uncapped_damage"),
    S::Int<&AssistSettings::party_change_anywhere>("assist.party_change_anywhere", 0, kMaxPartyChangeMode),
    S::Int<&AssistSettings::level_lock>("assist.level_lock", 0, kUnlockedMaxLevel),
}};

constexpr std::array<BuiltinDef, 5u> kDebugSpecs = {{
    D::String<&DebugSettings::log_level>("debug.log_level"),
    D::String<&DebugSettings::log_channels>("debug.log_channels"),
    D::Bool<&DebugSettings::debug_vram>("debug.debug_vram"),
    D::Bool<&DebugSettings::debug_noclip>("debug.debug_noclip"),
    D::Bool<&DebugSettings::developer_mode>("debug.developer_mode"),
}};

struct BuiltinTables {
    std::vector<SettingSpec> specs{};
    std::vector<internal::BuiltinAccessor> accessors{};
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

    for (const Span<const BuiltinDef> slice : {
             Span<const BuiltinDef>{kVideoSpecs},
             Span<const BuiltinDef>{kAudioSpecs},
             Span<const BuiltinDef>{kGameplaySpecs},
             Span<const BuiltinDef>{kUiSpecs},
             Span<const BuiltinDef>{kModSpecs},
             Span<const BuiltinDef>{kAssistSpecs},
             Span<const BuiltinDef>{kDebugSpecs},
         }) {
        append(slice);
    }
    return tables;
}

[[nodiscard]] const BuiltinTables& GetBuiltinTables() noexcept {
    static const BuiltinTables tables = BuildBuiltinTables();
    return tables;
}

} // namespace

namespace internal {

const BuiltinAccessor* FindBuiltinAccessor(u16 binding) noexcept {
    if (binding == kDynamicSettingBinding) return nullptr;
    const auto& accessors = GetBuiltinTables().accessors;
    const auto idx = static_cast<usize>(binding - 1u);
    return idx < accessors.size() ? &accessors[idx] : nullptr;
}

} // namespace internal

Span<const SettingSpec> BuiltinSettingSpecs() noexcept {
    return GetBuiltinTables().specs;
}

Span<const StrView> RetiredVideoKeys() noexcept {
    return kRetiredVideoKeys;
}

bool IsRetiredSettingKey(StrView key) noexcept {
    constexpr StrView kVideoPrefix = "video.";
    constexpr StrView kAtmospherePrefix = "display.atmosphere.";
    if (key.starts_with(kVideoPrefix)) {
        key.remove_prefix(kVideoPrefix.size());
    } else if (key.starts_with(kAtmospherePrefix)) {
        key.remove_prefix(kAtmospherePrefix.size());
    }
    return std::ranges::find(kRetiredVideoKeys, key) != kRetiredVideoKeys.end();
}

} // namespace client::settings
