#pragma once

// Unified Next-Gen client coordinator with pay-only-for-what-you-use subsystem
// bitflags: disabled subsystems hold nullptr (0 bytes, 0 ticks, 0 FrameGraph passes).

#include <engine/client/anim_graph.hpp>
#include <engine/client/camera_shake.hpp>
#include <engine/client/draw_batcher.hpp>
#include <engine/client/facial_anim.hpp>
#include <engine/client/feedback_world.hpp>
#include <engine/client/frame_graph.hpp>
#include <engine/client/gpu_particles.hpp>
#include <engine/client/hd2d_post.hpp>
#include <engine/client/material_maps.hpp>
#include <engine/client/skeletal_rig.hpp>
#include <engine/client/visual_registry.hpp>
#include <engine/client/weather_presets.hpp>
#include <engine/core/io/vfs.hpp>
#include <engine/core/math.hpp>
#include <engine/core/rng.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/rhi/rhi.hpp>
#if defined(ENGINE_HAS_NEXTGEN_FX) && defined(ENGINE_CLIENT_BUILT_WITH_FX)
  #define ENGINE_NEXTGEN_PIPELINE_FX 1
#endif
#ifdef ENGINE_NEXTGEN_PIPELINE_FX
  #include <engine/client/cloth_sim.hpp>
  #include <engine/client/fluid_sim.hpp>
  #include <engine/client/gi_volumetrics.hpp>
  #include <engine/client/lightmaps.hpp>
  #include <engine/client/shadow_atlas.hpp>
  #include <engine/client/sky_light.hpp>
  #include <engine/client/vsm.hpp>
#endif

#include <functional>
#include <memory>
#include <vector>

namespace client {

inline constexpr f32 kDefaultWorldMaxAnisotropy = 8.0f;
inline constexpr f32 kCrispPixelAnisotropy = 1.0f;
inline constexpr usize kDefaultNextGenDrawCapacity = 256u;
inline constexpr usize kDefaultNextGenParticleCapacity = 512u;
inline constexpr u32 kDefaultNextGenFluidGrid = 16u;
inline constexpr u64 kDefaultNextGenSeed = 0x5EED'0002ULL;
inline constexpr f32 kMsPerSecond = 1000.0f;
inline constexpr u32 kMinRumbleDurationMs = 1u;
inline constexpr f32 kRainCoolingMultiplier = 1.6f;
inline constexpr f32 kDefaultWindVorticityScale = 0.25f;
inline constexpr f32 kDefaultCombatTrauma = 0.65f;
inline constexpr f32 kDefaultCombatRecoilMag = 4.0f;
inline constexpr u32 kDefaultCombatSparkBurst = 24u;
inline constexpr f32 kDefaultCombatFireFuel = 2.0f;
inline constexpr f32 kDefaultCombatFireTempK = 1800.0f;
inline constexpr f32 kDefaultCombatFireSoot = 0.6f;
inline constexpr f32 kDefaultCombatRippleStrength = 0.5f;
inline constexpr f32 kWeatherParamEpsilon = 1e-4f;
inline constexpr usize kDefaultNotifyReserve = 16u;
inline constexpr u32 kDefaultHapticDeviceId = 0u;
inline constexpr u32 kDefaultActiveLightCount = 1u;
inline constexpr u32 kVsmPoolTexDimMin = 128u;
inline constexpr i32 kMesh3dBackendPriority = 10;
inline constexpr i32 kRig2dBackendPriority = 5;

enum class NextGenSubsystem : u16 {
    DrawBatcher = 1u << 0u,
    MaterialMaps = 1u << 1u,
    ShadowAtlas = 1u << 2u,
    VirtualShadowMap = 1u << 3u,
    SkyLight = 1u << 4u,
    Lightmaps = 1u << 5u,
    LightingGi = 1u << 6u,
    GpuParticles = 1u << 7u,
    ShallowWater = 1u << 8u,
    SmokeFire = 1u << 9u,
    AnimGraph = 1u << 10u,
    Cloth = 1u << 11u,
    Facial = 1u << 12u,
    CameraShake = 1u << 13u,
    Feedback = 1u << 14u,
};

[[nodiscard]] constexpr u32 SubsystemBit(NextGenSubsystem s) noexcept {
    return static_cast<u32>(s);
}

inline constexpr u32 kNextGenSubsystemCount = 15u;
inline constexpr u32 kNextGenSubsystemsNone = 0u;
inline constexpr u32 kNextGenSubsystemsAll = (1u << kNextGenSubsystemCount) - 1u;
inline constexpr u32 kNextGenSubsystemsLean =
    SubsystemBit(NextGenSubsystem::DrawBatcher) | SubsystemBit(NextGenSubsystem::Feedback);

enum class ShadowBackendKind : u8 { None = 0, ShadowAtlas, VirtualShadowMap };

[[nodiscard]] constexpr ShadowBackendKind SelectShadowBackend(rhi::FeatureTier tier) noexcept {
    if (tier == rhi::FeatureTier::High || tier == rhi::FeatureTier::Ultra) return ShadowBackendKind::VirtualShadowMap;
    return tier == rhi::FeatureTier::Standard ? ShadowBackendKind::ShadowAtlas : ShadowBackendKind::None;
}

[[nodiscard]] constexpr rhi::SamplerDesc
MakeWorldSamplerDesc(const rhi::DeviceCapabilities& caps,
                     f32 requested_anisotropy = kDefaultWorldMaxAnisotropy) noexcept {
    if (!caps.supports_anisotropy) return rhi::SamplerDesc{true, false, false, kCrispPixelAnisotropy};
    const f32 clamped = requested_anisotropy < kCrispPixelAnisotropy ? kCrispPixelAnisotropy : requested_anisotropy;
    return rhi::SamplerDesc{true, false, true, clamped};
}

[[nodiscard]] constexpr rhi::SamplerDesc MakePixelSamplerDesc() noexcept {
    return rhi::SamplerDesc{false, false, false, kCrispPixelAnisotropy};
}

struct NextGenAccessibilityConfig {
    f32 screen_shake_scale = 1.0f;
};

struct NextGenRumbleEvent {
    u32 device_id = kDefaultHapticDeviceId;
    f32 low_frequency = 0.0f;
    f32 high_frequency = 0.0f;
    u32 duration_ms = 0u;
};

using RumbleForwardFn = std::function<void(const NextGenRumbleEvent&)>;

struct NextGenConfig {
    rhi::DeviceCapabilities caps{};
    u32 viewport_width = kDefaultHd2dTargetWidth, viewport_height = kDefaultHd2dTargetHeight;
    Hd2dPresetId post_preset = Hd2dPresetId::Hd2dBalanced;
#ifdef ENGINE_NEXTGEN_PIPELINE_FX
    DirectionalLight sun = MakeDirectionalLightFromAngles(kDefaultSunElevationDeg, kDefaultSunAzimuthDeg,
                                                          kDefaultSunRadianceColor, kDefaultSunIntensity);
#endif
    WeatherKind weather = WeatherKind::Clear;
    f32 weather_intensity = 1.0f;
#ifdef ENGINE_NEXTGEN_PIPELINE_FX
    f32 time_of_day_hours = kDefaultNoonHour;
#else
    f32 time_of_day_hours = 12.0f;
#endif
    NextGenAccessibilityConfig accessibility{};
    usize draw_packet_capacity = kDefaultNextGenDrawCapacity, gpu_particle_capacity = kDefaultNextGenParticleCapacity;
    u32 water_grid_width = kDefaultNextGenFluidGrid, water_grid_height = kDefaultNextGenFluidGrid;
    u32 smoke_grid_width = kDefaultNextGenFluidGrid, smoke_grid_height = kDefaultNextGenFluidGrid;
    u64 rng_seed = kDefaultNextGenSeed;
    u32 active_light_count = kDefaultActiveLightCount, subsystem_mask = kNextGenSubsystemsAll;
};

struct NextGenFrameInputs {
    f32 dt_sec = 0.0f;
    Vec3 focus_world_pos{0.0f}, owner_velocity{0.0f};
    WeatherKind weather = WeatherKind::Clear;
    f32 weather_intensity = 1.0f;
#ifdef ENGINE_NEXTGEN_PIPELINE_FX
    f32 time_of_day_hours = kDefaultNoonHour;
#else
    f32 time_of_day_hours = 12.0f;
#endif
    f32 screen_shake_scale = 1.0f;
    u32 active_light_count = kDefaultActiveLightCount, haptic_device_id = kDefaultHapticDeviceId;
    const SceneDepthSurface* particle_depth = nullptr;
    const anim::SkeletonDesc* anim_skeleton = nullptr;
    StrID active_visual_asset{}, active_cloth_socket{};
    bool update_feedback = true;
};

struct NextGenCombatHitEvent {
    Vec3 world_pos{0.0f}, recoil_dir{0.0f, 0.0f, -1.0f};
    f32 trauma = kDefaultCombatTrauma, recoil_magnitude = kDefaultCombatRecoilMag;
    u32 spark_burst_count = kDefaultCombatSparkBurst, device_id = kDefaultHapticDeviceId;
    f32 fire_fuel = kDefaultCombatFireFuel, fire_temp_kelvin = kDefaultCombatFireTempK;
    f32 fire_soot = kDefaultCombatFireSoot, haptic_gain = 1.0f;
    f32 water_ripple_strength = kDefaultCombatRippleStrength;
    BuiltinFeedbackCue haptic_cue = BuiltinFeedbackCue::HitCrit;
    StrID custom_haptic_cue{};
};

struct NextGenFrameReport {
    rhi::FeatureTier feature_tier = rhi::FeatureTier::Basic;
    ShadowBackendKind shadow_backend = ShadowBackendKind::None;
    Hd2dPostConfig effective_post{};
#ifdef ENGINE_NEXTGEN_PIPELINE_FX
    LightingGiOutputs gi_outputs{};
#endif
    DrawBatchStats batch_stats{};
#ifdef ENGINE_NEXTGEN_PIPELINE_FX
    VsmFrameStats vsm_stats{};
#endif
    FGCompileResult graph_stats{};
    CameraShakeOutput shake{};
    FeedbackDeviceOutput haptic{};
    Vec3 weather_wind{0.0f};
    u32 live_gpu_particles = 0u;
    f32 peak_fire_luminance = 0.0f;
    f32 peak_water_height = 0.0f;
    bool cloth_socket_anchored = false;
    Vec3 cloth_pin_world{0.0f};
    FacialExpressionState facial{};
    u64 frame_index = 0u;
    u32 optional_ticks = 0u;
};

class NextGenPipeline {
public:
    NextGenPipeline();

    void BindExternalServices(VisualRegistry* visuals, FeedbackWorld* feedback) noexcept;
    void SetRumbleCallback(RumbleForwardFn callback);

    void Configure(const NextGenConfig& config);
    [[nodiscard]] const NextGenConfig& Config() const noexcept { return m_config; }

    void SetSubsystemMask(u32 mask);
    void EnableSubsystem(NextGenSubsystem subsystem);
    void DisableSubsystem(NextGenSubsystem subsystem) noexcept;
    [[nodiscard]] bool IsSubsystemEnabled(NextGenSubsystem subsystem) const noexcept;
    [[nodiscard]] u32 SubsystemMask() const noexcept { return m_subsystem_mask; }
    [[nodiscard]] usize ActiveSubsystemBytes() const noexcept;

    void ResolveMaterialBundle(const io::Vfs* vfs, StrView dev_root, StrView diffuse_path);
    [[nodiscard]] const MaterialMaps& ActiveMaterials() const noexcept { return m_materials; }
#ifdef ENGINE_NEXTGEN_PIPELINE_FX
    void SetLightmap(Opt<LightmapSet> lightmap);
    [[nodiscard]] const LightmapSet* Lightmap() const noexcept { return m_lightmap.get(); }
    [[nodiscard]] Vec3 EvaluateIndirectIrradiance(Vec2 lightmap_uv, Vec3 world_normal) const noexcept;
#endif
    bool RegisterSkeletalAsset(StrID asset_id, SkeletalAsset asset, bool is_rig_2d = false);

    void BeginDrawBatch() noexcept;
    bool SubmitDrawPacket(const DrawPacket& packet);
    void TriggerCombatHit(const NextGenCombatHitEvent& hit) noexcept;
    void StepFrame(const NextGenFrameInputs& inputs);

    [[nodiscard]] FGCompileResult RebuildFrameGraph();
    [[nodiscard]] FGCompileResult CompileFrameGraph();
    [[nodiscard]] rhi::FrameStats ExecuteFrameGraph(rhi::Device& device);

    [[nodiscard]] rhi::FeatureTier ActiveTier() const noexcept { return m_active_tier; }
    [[nodiscard]] ShadowBackendKind ActiveShadowBackend() const noexcept { return m_shadow_backend; }
    [[nodiscard]] const Hd2dPostConfig& EffectivePostConfig() const noexcept { return m_effective_post; }
    [[nodiscard]] const NextGenFrameReport& LastReport() const noexcept { return m_report; }
#ifdef ENGINE_NEXTGEN_PIPELINE_FX
    [[nodiscard]] const LightingGiOutputs& GiOutputs() const noexcept { return m_gi_outputs; }
#endif
    [[nodiscard]] FrameGraph& Graph() noexcept { return m_frame_graph; }
    [[nodiscard]] const FrameGraph& Graph() const noexcept { return m_frame_graph; }

    // Non-allocating nullable accessors.
    [[nodiscard]] const DrawBatcher* TryBatcher() const noexcept { return m_batcher.get(); }
#ifdef ENGINE_NEXTGEN_PIPELINE_FX
    [[nodiscard]] const ShadowAtlas* TryShadows() const noexcept { return m_shadow_atlas.get(); }
    [[nodiscard]] const VirtualShadowMap* TryVsm() const noexcept { return m_vsm.get(); }
    [[nodiscard]] const SkyLightProbe* TrySky() const noexcept { return m_sky_probe.get(); }
    [[nodiscard]] const ShallowWaterSim* TryWater() const noexcept { return m_water.get(); }
    [[nodiscard]] const SmokeFireSim* TrySmokeFire() const noexcept { return m_smoke_fire.get(); }
    [[nodiscard]] const ClothSolver* TryCloth() const noexcept { return m_cloth.get(); }
#endif
    [[nodiscard]] const GpuParticleSystem* TryGpuParticles() const noexcept { return m_gpu_particles.get(); }
    [[nodiscard]] const CameraShake* TryShake() const noexcept { return m_camera_shake.get(); }
    [[nodiscard]] const AnimGraph* TryAnimation() const noexcept { return m_anim_graph.get(); }
    [[nodiscard]] const FacialRig* TryFacial() const noexcept { return m_facial.get(); }

    // Mutable accessors lazily enable and allocate the subsystem if currently disabled.
    [[nodiscard]] DrawBatcher& Batcher();
#ifdef ENGINE_NEXTGEN_PIPELINE_FX
    [[nodiscard]] ShadowAtlas& Shadows();
    [[nodiscard]] VirtualShadowMap& Vsm();
    [[nodiscard]] ShallowWaterSim& Water();
    [[nodiscard]] SmokeFireSim& SmokeFire();
    [[nodiscard]] ClothSolver& Cloth();
#endif
    [[nodiscard]] GpuParticleSystem& GpuParticles();
    [[nodiscard]] CameraShake& Shake();
    [[nodiscard]] AnimGraph& Animation();
    [[nodiscard]] FacialRig& Facial();
    [[nodiscard]] VisualRegistry& Visuals() noexcept;
    [[nodiscard]] FeedbackWorld& Feedback() noexcept;
    [[nodiscard]] const anim::PoseBuffer& CurrentPose() const noexcept { return m_pose; }

private:
    void ApplySubsystemMask();
    void EnsureVisualBackends();
#ifdef ENGINE_NEXTGEN_PIPELINE_FX
    void UpdateSkyIfNeeded(WeatherKind weather, f32 intensity, f32 time_of_day_hours) noexcept;
#endif
    void StepVfxAndFeel(const NextGenFrameInputs& inputs, const Vec3& wind_vec) noexcept;
    void StepAnimClothAndFacial(const NextGenFrameInputs& inputs, const Vec3& wind_vec);

    NextGenConfig m_config{};
    u32 m_subsystem_mask = kNextGenSubsystemsNone;
    rhi::FeatureTier m_active_tier = rhi::FeatureTier::Basic;
    ShadowBackendKind m_shadow_backend = ShadowBackendKind::None;
    Hd2dPostConfig m_effective_post{};
    MaterialMaps m_materials{};
    FrameGraph m_frame_graph{};
    FGCompileResult m_compile_result{};
#ifdef ENGINE_NEXTGEN_PIPELINE_FX
    LightingGiOutputs m_gi_outputs{};
#endif
    core::Xoshiro256PlusPlus m_rng;

    std::unique_ptr<DrawBatcher> m_batcher{};
#ifdef ENGINE_NEXTGEN_PIPELINE_FX
    std::unique_ptr<ShadowAtlas> m_shadow_atlas{};
    std::unique_ptr<VirtualShadowMap> m_vsm{};
    std::unique_ptr<SkyLightProbe> m_sky_probe{};
    std::unique_ptr<LightmapSet> m_lightmap{};
    std::unique_ptr<ShallowWaterSim> m_water{};
    std::unique_ptr<SmokeFireSim> m_smoke_fire{};
    std::unique_ptr<ClothSolver> m_cloth{};
#endif
    std::unique_ptr<GpuParticleSystem> m_gpu_particles{};
    std::unique_ptr<CameraShake> m_camera_shake{};
    std::unique_ptr<AnimGraph> m_anim_graph{};
    std::unique_ptr<FacialRig> m_facial{};

    VisualRegistry m_owned_visuals{};
    FeedbackWorld m_owned_feedback{};
    VisualRegistry* m_visuals = nullptr;
    FeedbackWorld* m_feedback = nullptr;
    RumbleForwardFn m_rumble_callback{};
    std::shared_ptr<SkeletalVisualBackend> m_mesh3d_backend{};
    std::shared_ptr<SkeletalVisualBackend> m_rig2d_backend{};
    anim::PoseBuffer m_pose{};
    std::vector<AnimNotifyEvent> m_notify_scratch;
    WeatherKind m_last_sky_weather = WeatherKind::Clear;
    f32 m_last_sky_intensity = -1.0f;
    f32 m_last_sky_hour = -1.0f;
    u64 m_frame_index = 0u;
    NextGenFrameReport m_report{};
};

} // namespace client
