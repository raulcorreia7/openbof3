#pragma once

// Engine C++23 SDK contract header for game modules.
//
// C/C++ game modules implement the flat versioned C11 contract
// (`sdk::GameModuleContract` <-> `sdk::HostServiceTable`) exported via
// `engine_game_module_get_api` in `<sdk/contract.hpp>`. No STL or RTTI types
// cross the module boundary.

#include <engine/sim/game_host.hpp>

#include <limits>
#include <sdk/contract.hpp>
#include <sdk/runtime.hpp>
#include <utility>

namespace sdk {

using sim::GameHost;

using LocalLight = ::EngineLocalLight;
using ShadowCaster = ::EngineShadowCaster;
using UiActionEvent = ::EngineUiActionEvent;
using AuraSample = ::EngineAuraSample;
using VfxCue = ::EngineVfxCue;

inline constexpr core::u32 kLightPriorityPersistentWorld = ENGINE_LIGHT_PRIORITY_PERSISTENT_WORLD;
inline constexpr core::u32 kLightPrioritySecondaryAccent = ENGINE_LIGHT_PRIORITY_SECONDARY_ACCENT;
inline constexpr core::u32 kLightFlagCastsShadow = ENGINE_LIGHT_FLAG_CASTS_SHADOW;
inline constexpr core::u32 kLightFlagWorldSpace = ENGINE_LIGHT_FLAG_WORLD_SPACE;
inline constexpr core::u32 kLightFlagViewDepth = ENGINE_LIGHT_FLAG_VIEW_DEPTH;
inline constexpr core::u32 kVfxCueFlagHasLight = ENGINE_VFX_CUE_FLAG_HAS_LIGHT;
inline constexpr core::u32 kShadowCasterFlagNone = ENGINE_SHADOW_CASTER_FLAG_NONE;
inline constexpr core::u32 kShadowCasterFlagGrounded = ENGINE_SHADOW_CASTER_FLAG_GROUNDED;
inline constexpr core::u32 kShadowCasterFlagWorldSpace = ENGINE_SHADOW_CASTER_FLAG_WORLD_SPACE;
inline constexpr core::u8 kAudioMixQualityHardware16 = ENGINE_AUDIO_MIX_QUALITY_HARDWARE16;
inline constexpr core::u8 kAudioMixQualityStudioFloat32 = ENGINE_AUDIO_MIX_QUALITY_STUDIO_FLOAT32;

[[nodiscard]] inline bool SupportsVfxCues(const HostServiceTable* services) noexcept {
    return engine_supports_vfx_cues(services);
}

[[nodiscard]] inline bool SupportsLocalLights(const HostServiceTable* services) noexcept {
    return engine_supports_local_lights(services);
}

[[nodiscard]] inline bool SupportsShadowCasters(const HostServiceTable* services) noexcept {
    return engine_supports_shadow_casters(services);
}

[[nodiscard]] inline bool SupportsReplacedUiScreens(const HostServiceTable* services) noexcept {
    return engine_supports_replaced_ui_screens(services);
}

[[nodiscard]] inline bool SupportsUiActions(const HostServiceTable* services) noexcept {
    return engine_supports_ui_actions(services);
}

[[nodiscard]] inline bool SupportsAudioMixQuality(const HostServiceTable* services) noexcept {
    return engine_supports_audio_mix_quality(services);
}

[[nodiscard]] inline bool SupportsAuras(const HostServiceTable* services) noexcept {
    return engine_supports_auras(services);
}

[[nodiscard]] inline bool SubmitAuras(const HostServiceTable* services, core::Span<const AuraSample> samples) noexcept {
    if (!SupportsAuras(services)) return false;
    if (!std::in_range<core::u32>(samples.size())) return false;
    const auto count = static_cast<core::u32>(samples.size());
    return services->render->submit_auras(services->host, samples.data(), count) == 1u;
}

[[nodiscard]] inline bool SubmitVfxCues(const HostServiceTable* services, core::Span<const VfxCue> cues) noexcept {
    if (!SupportsVfxCues(services) || cues.size() > std::numeric_limits<core::u32>::max()) return false;
    return services->render->submit_vfx_cues(services->host, cues.empty() ? nullptr : cues.data(),
                                             static_cast<core::u32>(cues.size()));
}

[[nodiscard]] inline bool SubmitLocalLights(const HostServiceTable* services,
                                            core::Span<const LocalLight> lights) noexcept {
    if (!SupportsLocalLights(services) || lights.size() > std::numeric_limits<core::u32>::max()) return false;
    return services->render->submit_local_lights(services->host, lights.empty() ? nullptr : lights.data(),
                                                 static_cast<core::u32>(lights.size()));
}

[[nodiscard]] inline bool SubmitShadowCasters(const HostServiceTable* services,
                                              core::Span<const ShadowCaster> casters) noexcept {
    if (!SupportsShadowCasters(services) || casters.size() > std::numeric_limits<core::u32>::max()) return false;
    return services->render->submit_shadow_casters(services->host, casters.empty() ? nullptr : casters.data(),
                                                   static_cast<core::u32>(casters.size()));
}

[[nodiscard]] inline core::u32 GetReplacedUiScreensMask(const HostServiceTable* services) noexcept {
    if (!SupportsReplacedUiScreens(services)) return 0u;
    return services->ui->get_replaced_ui_screens_mask(services->host);
}

[[nodiscard]] inline bool PollUiAction(const HostServiceTable* services, UiActionEvent& out_event) noexcept {
    if (!SupportsUiActions(services)) return false;
    return services->ui->poll_ui_action(services->host, &out_event) != 0u;
}

inline void SetAudioMixQuality(const HostServiceTable* services, core::u8 quality, bool sfx_ducking) noexcept {
    if (!SupportsAudioMixQuality(services)) return;
    services->audio->set_mix_quality(services->host, quality, sfx_ducking ? core::u8{1u} : core::u8{0u});
}

} // namespace sdk
