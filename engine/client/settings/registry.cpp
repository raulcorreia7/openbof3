#include <engine/core/strings.hpp>

#include "settings_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <utility>
#include <vector>

namespace client::settings {
namespace {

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
    spec.default_value = internal::NormalizeDefaultForSpec(spec, desc.default_value);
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

void ReconcileDynamicSettingValue(const SettingSpec& spec, ClientSettings& settings) {
    if (const auto dyn_it = std::ranges::find(settings.dynamic_values, spec.id, &DynamicSettingEntry::id);
        dyn_it != settings.dynamic_values.end()) {
        dyn_it->value = internal::NormalizeDefaultForSpec(spec, dyn_it->value);
        return;
    }
    const StrView section = SettingConfigSection(spec);
    const StrView key = SettingConfigKey(spec);
    const auto unk_it =
        std::ranges::find_if(settings.preserved_unknown_toml, [section, key](const UnknownTomlEntry& e) {
            return e.section == section && e.key == key;
        });
    if (unk_it == settings.preserved_unknown_toml.end()) return;
    internal::StoreDynamicValue(settings, spec.id, internal::CoerceUnknownToml(spec, unk_it->value));
    settings.preserved_unknown_toml.erase(unk_it);
}

} // namespace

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
    for (const SettingSpec& spec : specs) (void)RegisterSpec(spec);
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
    m_observers.push_back(Observer{token, Str{prefix_or_id}, std::move(callback), owner_pack_id, generation});
    return token;
}

void SettingsRegistry::Unsubscribe(u64 token) noexcept {
    std::erase_if(m_observers, [token](const Observer& obs) { return obs.token == token; });
}

void SettingsRegistry::NotifyChanged(StrView setting_id) const {
    const std::vector<Observer> snapshot = m_observers;
    for (const Observer& obs : snapshot) {
        if (obs.prefix_or_id.empty() || setting_id.starts_with(obs.prefix_or_id)) obs.callback(setting_id);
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
    if (spec == nullptr) return internal::SetError(out_error, std::format(R"(unknown setting "{}")", key));
    if (!internal::ApplyParsedAssignment(*spec, core::TrimAscii(assignment.substr(eq + 1u)), settings, out_error)) {
        return false;
    }
    NotifyChanged(spec->id);
    return true;
}

bool SettingsRegistry::SyncOwnedModSettings(StrView owner_pack, u64 generation, Span<const ModSettingDescriptor> specs,
                                            ClientSettings* settings) {
    if (owner_pack.empty()) return false;
    const u32 owner_pack_id = SettingOwnerPackId(owner_pack);

    std::vector<SettingSpec> built;
    if (!BuildModSettingSpecs(owner_pack, owner_pack_id, generation, specs, *this, built)) return false;

    std::vector<u64> existing_generations;
    for (const auto& spec : m_owned_specs) {
        if (spec != nullptr && spec->owner_pack_id == owner_pack_id &&
            std::ranges::find(existing_generations, spec->generation) == existing_generations.end()) {
            existing_generations.push_back(spec->generation);
        }
    }
    for (const u64 old_gen : existing_generations) (void)RemoveByOwner(owner_pack_id, old_gen);
    for (SettingSpec& spec : built) (void)RegisterOwnedSpec(std::move(spec), owner_pack_id, generation);

    if (settings != nullptr) {
        for (const SettingSpec* spec : m_specs) {
            if (spec != nullptr && spec->owner_pack_id == owner_pack_id && spec->generation == generation) {
                ReconcileDynamicSettingValue(*spec, *settings);
            }
        }
    }
    return true;
}

ISettingsRegistry& DefaultSettingsRegistry() noexcept {
    static SettingsRegistry s_registry = SettingsRegistry::WithBuiltins();
    return s_registry;
}

namespace {

struct LookPresetTuple {
    LookPresetId id = LookPresetId::Vanilla;
    u32 internal_res = 0u;
    i32 aspect_mode = 0;
    i32 widescreen_mode = 0;
    i32 texture_scale = 0;
    i32 tex_3d_filter = 0;
    i32 pixel_art_smoothing = 0;
    i32 aa_mode = 0;
    i32 present_shader = 0;
    i32 post_aa_mode = 0;
    i32 dither_mode = 0;
    bool color_24bit = false;
    bool chroma_smooth = false;
    i32 motion_interpolation = 0;
    bool decoupled_render = false;
    i32 soft_shadows = 0;
    i32 texture_policy = 0;
    bool precise_geometry = false;
    i32 occlusion_reveal = 0;
};

constexpr std::array<LookPresetTuple, 5u> kLookPresets = {{
    {LookPresetId::Vanilla, 1u, static_cast<i32>(AspectMode::FitCrt), static_cast<i32>(WidescreenMode::Off), 0, 0, 0, 0,
     0, static_cast<i32>(PostAaMode::None), 0, false, false, static_cast<i32>(MotionInterpolationMode::Off), false, 0,
     0, false, 0},
    {LookPresetId::Enhanced, 0u, static_cast<i32>(AspectMode::Fit), static_cast<i32>(WidescreenMode::Auto), 2, 0, 1, 0,
     6, static_cast<i32>(PostAaMode::Cmaa2), 2, true, true, static_cast<i32>(MotionInterpolationMode::Smooth), true, 1,
     1, true, 2},
    {LookPresetId::Smooth, 0u, static_cast<i32>(AspectMode::Fit), static_cast<i32>(WidescreenMode::Auto), 4, 2, 2, 2, 7,
     static_cast<i32>(PostAaMode::None), 2, true, true, static_cast<i32>(MotionInterpolationMode::Smooth), true, 1, 1,
     true, 2},
    {LookPresetId::SteamDeck, 2u, static_cast<i32>(AspectMode::Fit), static_cast<i32>(WidescreenMode::Auto), 0, 0, 0, 0,
     6, static_cast<i32>(PostAaMode::None), 0, true, false, static_cast<i32>(MotionInterpolationMode::Standard), false,
     0, 1, true, 2},
    {LookPresetId::ModernHd, 0u, static_cast<i32>(AspectMode::Fit), static_cast<i32>(WidescreenMode::Auto), 4, 3, 2, 0,
     6, static_cast<i32>(PostAaMode::Cmaa2), 2, true, true, static_cast<i32>(MotionInterpolationMode::Smooth), true, 1,
     1, true, 2},
}};

void ClearSceneEffects(VideoSettings& v) noexcept {
    v.radiance_cascades = 0;
    v.radiance_all_lighting = false;
    v.diorama_details = false;
    v.modern_lighting = false;
    v.modern_shadows = false;
    v.ambient_occlusion = 0;
    v.rim_lighting = 0;
    v.bloom = 0;
    v.contact_shadows = 0;
    v.pbr_micro_relief = 0;
    v.pbr_shading = 0;
    v.ambient_particles = 0;
    v.water_effects = 0;
    v.depth_fog = 0;
    v.scene_detail = 0;
    v.surface_sheen = 0;
    v.depth_of_field = 0;
    v.battle_modern_fx = 0;
    v.combat_particles = 0;
    v.spell_impact_fx = 0;
    v.spell_particles = 0;
    v.status_aura_fx = 0;
    v.experimental_pbr_mode = 0;
    v.experimental_shadow_mode = 0;
    v.experimental_spell_aura_mode = 0;
}

[[nodiscard]] bool MatchesLookTuple(const VideoSettings& v, const LookPresetTuple& t) noexcept {
    return v.internal_res == t.internal_res && v.aspect_mode == t.aspect_mode &&
           v.widescreen_mode == t.widescreen_mode && v.texture_scale == t.texture_scale &&
           v.tex_3d_filter == t.tex_3d_filter && v.pixel_art_smoothing == t.pixel_art_smoothing &&
           v.aa_mode == t.aa_mode && v.present_shader == t.present_shader && v.post_aa_mode == t.post_aa_mode &&
           v.dither_mode == t.dither_mode && v.color_24bit == t.color_24bit && v.chroma_smooth == t.chroma_smooth &&
           v.motion_interpolation == t.motion_interpolation && v.decoupled_render == t.decoupled_render &&
           v.soft_shadows == t.soft_shadows && v.texture_policy == t.texture_policy &&
           v.precise_geometry == t.precise_geometry && v.occlusion_reveal == t.occlusion_reveal;
}

struct ScenePresetTuple {
    ScenePresetId id = ScenePresetId::Vanilla;
    bool check_light_sliders = false;
    i32 radiance_cascades = 0;
    i32 soft_shadows = 0;
    i32 light_intensity = kDefaultLightIntensity;
    i32 light_reach = kDefaultLightReach;
    i32 shadow_strength = kDefaultShadowStrength;
    bool modern_lighting = false;
    bool modern_shadows = false;
    bool diorama_details = false;
    bool radiance_all_lighting = false;
    i32 ambient_occlusion = 0;
    i32 rim_lighting = 0;
    i32 bloom = 0;
    i32 contact_shadows = 0;
    i32 pbr_micro_relief = 0;
    i32 pbr_shading = 0;
    i32 ambient_particles = 0;
    i32 water_effects = 0;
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
};

constexpr std::array<ScenePresetTuple, 5u> kScenePresets = {{
    {.id = ScenePresetId::Vanilla, .check_light_sliders = false},
    {
        .id = ScenePresetId::CrispHd,
        .check_light_sliders = true,
        .radiance_cascades = 1,
        .soft_shadows = 1,
        .light_intensity = 75,
        .light_reach = 90,
        .shadow_strength = 75,
        .modern_lighting = true,
        .modern_shadows = true,
        .ambient_occlusion = 1,
        .contact_shadows = 1,
    },
    {
        .id = ScenePresetId::Hd2d,
        .check_light_sliders = true,
        .radiance_cascades = 2,
        .soft_shadows = 2,
        .light_intensity = 100,
        .light_reach = 115,
        .shadow_strength = 100,
        .modern_lighting = true,
        .modern_shadows = true,
        .ambient_occlusion = 2,
        .rim_lighting = 1,
        .bloom = 1,
        .contact_shadows = 1,
        .pbr_shading = 1,
        .water_effects = 1,
        .scene_detail = 2,
        .battle_modern_fx = 1,
        .combat_particles = 1,
        .spell_impact_fx = 1,
        .spell_particles = 1,
    },
    {
        .id = ScenePresetId::Hd2dPlus,
        .check_light_sliders = true,
        .radiance_cascades = 3,
        .soft_shadows = 3,
        .light_intensity = 125,
        .light_reach = 135,
        .shadow_strength = 125,
        .modern_lighting = true,
        .modern_shadows = true,
        .radiance_all_lighting = true,
        .ambient_occlusion = 3,
        .rim_lighting = 3,
        .bloom = 3,
        .contact_shadows = 2,
        .pbr_micro_relief = 2,
        .pbr_shading = 3,
        .water_effects = 3,
        .depth_fog = 1,
        .scene_detail = 2,
        .surface_sheen = 2,
        .battle_modern_fx = 2,
        .combat_particles = 2,
        .spell_impact_fx = 2,
        .spell_particles = 2,
        .status_aura_fx = 2,
        .experimental_pbr_mode = 3,
        .experimental_spell_aura_mode = 3,
    },
    {
        .id = ScenePresetId::Diorama,
        .check_light_sliders = true,
        .radiance_cascades = 3,
        .soft_shadows = 3,
        .light_intensity = 130,
        .light_reach = 140,
        .shadow_strength = 135,
        .modern_lighting = true,
        .modern_shadows = true,
        .diorama_details = true,
        .ambient_occlusion = 2,
        .rim_lighting = 2,
        .bloom = 2,
        .contact_shadows = 3,
        .pbr_micro_relief = 1,
        .pbr_shading = 2,
        .ambient_particles = 1,
        .water_effects = 2,
        .depth_fog = 1,
        .scene_detail = 1,
        .surface_sheen = 1,
        .depth_of_field = 0,
        .battle_modern_fx = 1,
        .combat_particles = 1,
        .spell_impact_fx = 1,
        .spell_particles = 1,
        .status_aura_fx = 1,
    },
}};

[[nodiscard]] bool MatchesSceneTuple(const VideoSettings& v, const ScenePresetTuple& t) noexcept {
    if (t.check_light_sliders && (v.light_intensity != t.light_intensity || v.light_reach != t.light_reach ||
                                  v.shadow_strength != t.shadow_strength)) {
        return false;
    }
    return v.radiance_cascades == t.radiance_cascades && v.soft_shadows == t.soft_shadows &&
           v.modern_lighting == t.modern_lighting && v.modern_shadows == t.modern_shadows &&
           v.diorama_details == t.diorama_details && v.radiance_all_lighting == t.radiance_all_lighting &&
           v.ambient_occlusion == t.ambient_occlusion && v.rim_lighting == t.rim_lighting && v.bloom == t.bloom &&
           v.contact_shadows == t.contact_shadows && v.pbr_micro_relief == t.pbr_micro_relief &&
           v.pbr_shading == t.pbr_shading && v.ambient_particles == t.ambient_particles &&
           v.water_effects == t.water_effects && v.depth_fog == t.depth_fog && v.scene_detail == t.scene_detail &&
           v.surface_sheen == t.surface_sheen && v.depth_of_field == t.depth_of_field &&
           v.battle_modern_fx == t.battle_modern_fx && v.combat_particles == t.combat_particles &&
           v.spell_impact_fx == t.spell_impact_fx && v.spell_particles == t.spell_particles &&
           v.status_aura_fx == t.status_aura_fx && v.experimental_pbr_mode == t.experimental_pbr_mode &&
           v.experimental_shadow_mode == t.experimental_shadow_mode &&
           v.experimental_spell_aura_mode == t.experimental_spell_aura_mode;
}

struct AudioPresetTuple {
    AudioPresetId id = AudioPresetId::Vanilla;
    i32 mix_quality = 0;
    i32 voice_interpolation = 0;
    i32 character = 0;
    f32 stereo_width = 1.0f;
    bool low_pass = false;
    i32 latency_mode = 1;
};

constexpr std::array<AudioPresetTuple, 5u> kAudioPresets = {{
    {AudioPresetId::Vanilla, 0, 0, 0, 1.00f, false, 1},
    {AudioPresetId::ModernStudio, 1, 2, 2, 1.10f, false, 0},
    {AudioPresetId::WarmAnalog, 1, 1, 1, 1.00f, true, 1},
    {AudioPresetId::WideCinema, 1, 2, 2, 1.35f, false, 1},
    {AudioPresetId::HeadphonesNight, 1, 1, 1, 0.85f, true, 2},
}};

constexpr f32 kStereoWidthTolerance = 0.005f;

struct FeedbackPresetTuple {
    FeedbackPresetId id = FeedbackPresetId::Off;
    i32 vibration_strength = 0;
    i32 screen_shake = 0;
    bool vibration_combat = false;
    bool vibration_field = false;
    bool vibration_ui = false;
    bool audio_ducking = false;
};

constexpr std::array<FeedbackPresetTuple, 5u> kFeedbackPresets = {{
    {FeedbackPresetId::Off, 0, 0, false, false, false, false},
    {FeedbackPresetId::Subtle, 40, 20, true, true, true, false},
    {FeedbackPresetId::Modern, 75, 50, true, true, true, true},
    {FeedbackPresetId::Arcade, 100, 90, true, true, true, true},
    {FeedbackPresetId::HapticsOnly, 80, 0, true, true, true, false},
}};

} // namespace

void ApplyLookPreset(VideoSettings& v, LookPresetId id) noexcept {
    for (const LookPresetTuple& t : kLookPresets) {
        if (t.id != id) continue;
        ClearSceneEffects(v);
        v.light_intensity = kDefaultLightIntensity;
        v.light_reach = kDefaultLightReach;
        v.shadow_strength = kDefaultShadowStrength;
        v.base_light = kDefaultBaseLight;
        v.internal_res = t.internal_res;
        v.aspect_mode = t.aspect_mode;
        v.widescreen_mode = t.widescreen_mode;
        v.texture_scale = t.texture_scale;
        v.tex_3d_filter = t.tex_3d_filter;
        v.pixel_art_smoothing = t.pixel_art_smoothing;
        v.aa_mode = t.aa_mode;
        v.present_shader = t.present_shader;
        v.post_aa_mode = t.post_aa_mode;
        v.dither_mode = t.dither_mode;
        v.color_24bit = t.color_24bit;
        v.chroma_smooth = t.chroma_smooth;
        v.motion_interpolation = t.motion_interpolation;
        v.decoupled_render = t.decoupled_render;
        v.soft_shadows = t.soft_shadows;
        v.texture_policy = t.texture_policy;
        v.precise_geometry = t.precise_geometry;
        v.occlusion_reveal = t.occlusion_reveal;
        v.look_preset = static_cast<i32>(id);
        return;
    }
    v.look_preset = static_cast<i32>(LookPresetId::Custom);
}

LookPresetId DetectLookPreset(const VideoSettings& v) noexcept {
    for (const LookPresetTuple& t : kLookPresets) {
        if (MatchesLookTuple(v, t)) return t.id;
    }
    return LookPresetId::Custom;
}

void ApplyScenePreset(VideoSettings& v, ScenePresetId id) noexcept {
    for (const ScenePresetTuple& t : kScenePresets) {
        if (t.id != id) continue;
        v.day_night_cycle = 0;
        v.weather = 0;
        v.color_grade = 0;
        v.base_light = kDefaultBaseLight;
        if (t.check_light_sliders) {
            v.light_intensity = t.light_intensity;
            v.light_reach = t.light_reach;
            v.shadow_strength = t.shadow_strength;
        }
        v.radiance_cascades = t.radiance_cascades;
        v.soft_shadows = t.soft_shadows;
        v.modern_lighting = t.modern_lighting;
        v.modern_shadows = t.modern_shadows;
        v.diorama_details = t.diorama_details;
        v.radiance_all_lighting = t.radiance_all_lighting;
        v.ambient_occlusion = t.ambient_occlusion;
        v.rim_lighting = t.rim_lighting;
        v.bloom = t.bloom;
        v.contact_shadows = t.contact_shadows;
        v.pbr_micro_relief = t.pbr_micro_relief;
        v.pbr_shading = t.pbr_shading;
        v.ambient_particles = t.ambient_particles;
        v.water_effects = t.water_effects;
        v.depth_fog = t.depth_fog;
        v.scene_detail = t.scene_detail;
        v.surface_sheen = t.surface_sheen;
        v.depth_of_field = t.depth_of_field;
        v.battle_modern_fx = t.battle_modern_fx;
        v.combat_particles = t.combat_particles;
        v.spell_impact_fx = t.spell_impact_fx;
        v.spell_particles = t.spell_particles;
        v.status_aura_fx = t.status_aura_fx;
        v.experimental_pbr_mode = t.experimental_pbr_mode;
        v.experimental_shadow_mode = t.experimental_shadow_mode;
        v.experimental_spell_aura_mode = t.experimental_spell_aura_mode;
        v.scene_preset = static_cast<i32>(id);
        return;
    }
    v.scene_preset = static_cast<i32>(ScenePresetId::Custom);
}

ScenePresetId DetectScenePreset(const VideoSettings& v) noexcept {
    if (v.day_night_cycle != 0 || v.weather != 0 || v.color_grade != 0 || v.base_light != kDefaultBaseLight) {
        return ScenePresetId::Custom;
    }
    for (const ScenePresetTuple& t : kScenePresets) {
        if (MatchesSceneTuple(v, t)) return t.id;
    }
    return ScenePresetId::Custom;
}

void ApplyAudioPreset(AudioSettings& a, AudioPresetId id) noexcept {
    for (const AudioPresetTuple& t : kAudioPresets) {
        if (t.id != id) continue;
        a.audio_mix_quality = t.mix_quality;
        a.audio_voice_interpolation = t.voice_interpolation;
        a.audio_character = t.character;
        a.audio_stereo_width = t.stereo_width;
        a.audio_low_pass = t.low_pass;
        a.audio_latency_mode = t.latency_mode;
        return;
    }
}

AudioPresetId DetectAudioPreset(const AudioSettings& a) noexcept {
    if (!std::isfinite(a.audio_stereo_width)) return AudioPresetId::Custom;
    for (const AudioPresetTuple& t : kAudioPresets) {
        if (a.audio_mix_quality == t.mix_quality && a.audio_voice_interpolation == t.voice_interpolation &&
            a.audio_character == t.character &&
            std::fabs(a.audio_stereo_width - t.stereo_width) <= kStereoWidthTolerance &&
            a.audio_low_pass == t.low_pass && a.audio_latency_mode == t.latency_mode) {
            return t.id;
        }
    }
    return AudioPresetId::Custom;
}

void ApplyFeedbackPreset(GameplaySettings& g, FeedbackPresetId id) noexcept {
    for (const FeedbackPresetTuple& t : kFeedbackPresets) {
        if (t.id != id) continue;
        g.vibration_strength = t.vibration_strength;
        g.screen_shake = t.screen_shake;
        g.vibration_combat = t.vibration_combat;
        g.vibration_field = t.vibration_field;
        g.vibration_ui = t.vibration_ui;
        g.feedback_audio_ducking = t.audio_ducking;
        return;
    }
}

FeedbackPresetId DetectFeedbackPreset(const GameplaySettings& g) noexcept {
    for (const FeedbackPresetTuple& t : kFeedbackPresets) {
        if (g.vibration_strength == t.vibration_strength && g.screen_shake == t.screen_shake &&
            g.vibration_combat == t.vibration_combat && g.vibration_field == t.vibration_field &&
            g.vibration_ui == t.vibration_ui && g.feedback_audio_ducking == t.audio_ducking) {
            return t.id;
        }
    }
    return FeedbackPresetId::Custom;
}

} // namespace client::settings
