#pragma once

// Unified Next-Gen client coordinator with pay-only-for-what-you-use subsystem
// bitflags: disabled subsystems hold nullptr (0 bytes, 0 ticks, 0 FrameGraph passes).

#include <engine/client/frame_graph.hpp>
#include <engine/client/hd2d_post.hpp>
#include <engine/client/weather_presets.hpp>
#include <engine/core/math.hpp>
#include <engine/core/memory/heap_box.hpp>
#include <engine/core/strings.hpp>
#include <engine/rhi/rhi.hpp>

#include <functional>
#include <memory>

namespace io {
class Vfs;
} // namespace io

namespace sim::anim {
struct PoseBuffer;
struct SkeletonDesc;
} // namespace sim::anim

namespace client {

class AnimGraph;
class CameraShake;
class DrawBatcher;
class FacialRig;
class FeedbackWorld;
class GpuParticleSystem;
class VisualRegistry;
enum class BuiltinFeedbackCue : core::u8;
struct DrawPacket;
struct MaterialMaps;
struct SceneDepthSurface;
struct SkeletalAsset;

inline constexpr core::f32 kDefaultWorldMaxAnisotropy = 8.0f;
inline constexpr core::f32 kCrispPixelAnisotropy = 1.0f;
inline constexpr core::usize kDefaultNextGenDrawCapacity = 256u;
inline constexpr core::usize kDefaultNextGenParticleCapacity = 512u;
inline constexpr core::u32 kDefaultNextGenFluidGrid = 16u;
inline constexpr core::u64 kDefaultNextGenSeed = 0x5EED'0002ULL;
inline constexpr core::f32 kMsPerSecond = 1000.0f;
inline constexpr core::u32 kMinRumbleDurationMs = 1u;
inline constexpr core::f32 kRainCoolingMultiplier = 1.6f;
inline constexpr core::f32 kDefaultWindVorticityScale = 0.25f;
inline constexpr core::f32 kDefaultCombatTrauma = 0.65f;
inline constexpr core::f32 kDefaultCombatRecoilMag = 4.0f;
inline constexpr core::u32 kDefaultCombatSparkBurst = 24u;
inline constexpr core::f32 kDefaultCombatFireFuel = 2.0f;
inline constexpr core::f32 kDefaultCombatFireTempK = 1800.0f;
inline constexpr core::f32 kDefaultCombatFireSoot = 0.6f;
inline constexpr core::f32 kDefaultCombatRippleStrength = 0.5f;
inline constexpr core::f32 kWeatherParamEpsilon = 1e-4f;
inline constexpr core::usize kDefaultNotifyReserve = 16u;
inline constexpr core::u32 kDefaultHapticDeviceId = 0u;
inline constexpr core::u32 kDefaultActiveLightCount = 1u;
inline constexpr core::u32 kVsmPoolTexDimMin = 128u;
inline constexpr core::i32 kMesh3dBackendPriority = 10;
inline constexpr core::i32 kRig2dBackendPriority = 5;

enum class NextGenSubsystem : core::u16 {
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

[[nodiscard]] constexpr core::u32 SubsystemBit(NextGenSubsystem s) noexcept {
    return static_cast<core::u32>(s);
}

inline constexpr core::u32 kNextGenSubsystemCount = 15u;
inline constexpr core::u32 kNextGenSubsystemsNone = 0u;
inline constexpr core::u32 kNextGenSubsystemsAll = (1u << kNextGenSubsystemCount) - 1u;
inline constexpr core::u32 kNextGenSubsystemsLean =
    SubsystemBit(NextGenSubsystem::DrawBatcher) | SubsystemBit(NextGenSubsystem::Feedback);

enum class ShadowBackendKind : core::u8 { None = 0, ShadowAtlas, VirtualShadowMap };

[[nodiscard]] constexpr ShadowBackendKind SelectShadowBackend(rhi::FeatureTier tier) noexcept {
    if (tier == rhi::FeatureTier::High || tier == rhi::FeatureTier::Ultra) return ShadowBackendKind::VirtualShadowMap;
    return tier == rhi::FeatureTier::Standard ? ShadowBackendKind::ShadowAtlas : ShadowBackendKind::None;
}

[[nodiscard]] constexpr rhi::SamplerDesc
MakeWorldSamplerDesc(const rhi::DeviceCapabilities& caps,
                     core::f32 requested_anisotropy = kDefaultWorldMaxAnisotropy) noexcept {
    if (!caps.supports_anisotropy) return rhi::SamplerDesc{true, false, false, kCrispPixelAnisotropy};
    const core::f32 clamped =
        requested_anisotropy < kCrispPixelAnisotropy ? kCrispPixelAnisotropy : requested_anisotropy;
    return rhi::SamplerDesc{true, false, true, clamped};
}

[[nodiscard]] constexpr rhi::SamplerDesc MakePixelSamplerDesc() noexcept {
    return rhi::SamplerDesc{false, false, false, kCrispPixelAnisotropy};
}

struct NextGenAccessibilityConfig {
    core::f32 screen_shake_scale = 1.0f;
};

struct NextGenRumbleEvent {
    core::u32 device_id = kDefaultHapticDeviceId;
    core::f32 low_frequency = 0.0f;
    core::f32 high_frequency = 0.0f;
    core::u32 duration_ms = 0u;
};

using RumbleForwardFn = std::function<void(const NextGenRumbleEvent&)>;

struct NextGenConfig {
    rhi::DeviceCapabilities caps{};
    core::u32 viewport_width = kDefaultHd2dTargetWidth, viewport_height = kDefaultHd2dTargetHeight;
    Hd2dPresetId post_preset = Hd2dPresetId::Hd2dBalanced;
    WeatherKind weather = WeatherKind::Clear;
    core::f32 weather_intensity = 1.0f;
    core::f32 time_of_day_hours = 12.0f;
    NextGenAccessibilityConfig accessibility{};
    core::usize draw_packet_capacity = kDefaultNextGenDrawCapacity;
    core::usize gpu_particle_capacity = kDefaultNextGenParticleCapacity;
    core::u32 water_grid_width = kDefaultNextGenFluidGrid, water_grid_height = kDefaultNextGenFluidGrid;
    core::u32 smoke_grid_width = kDefaultNextGenFluidGrid, smoke_grid_height = kDefaultNextGenFluidGrid;
    core::u64 rng_seed = kDefaultNextGenSeed;
    core::u32 active_light_count = kDefaultActiveLightCount, subsystem_mask = kNextGenSubsystemsAll;
};

struct NextGenFrameInputs {
    core::f32 dt_sec = 0.0f;
    core::Vec3 focus_world_pos{0.0f}, owner_velocity{0.0f};
    WeatherKind weather = WeatherKind::Clear;
    core::f32 weather_intensity = 1.0f;
    core::f32 time_of_day_hours = 12.0f;
    core::f32 screen_shake_scale = 1.0f;
    core::u32 active_light_count = kDefaultActiveLightCount, haptic_device_id = kDefaultHapticDeviceId;
    const SceneDepthSurface* particle_depth = nullptr;
    const sim::anim::SkeletonDesc* anim_skeleton = nullptr;
    core::StrID active_visual_asset{}, active_cloth_socket{};
    bool update_feedback = true;
};

struct NextGenCombatHitEvent {
    core::Vec3 world_pos{0.0f}, recoil_dir{0.0f, 0.0f, -1.0f};
    core::f32 trauma = kDefaultCombatTrauma, recoil_magnitude = kDefaultCombatRecoilMag;
    core::u32 spark_burst_count = kDefaultCombatSparkBurst, device_id = kDefaultHapticDeviceId;
    core::f32 fire_fuel = kDefaultCombatFireFuel, fire_temp_kelvin = kDefaultCombatFireTempK;
    core::f32 fire_soot = kDefaultCombatFireSoot, haptic_gain = 1.0f;
    core::f32 water_ripple_strength = kDefaultCombatRippleStrength;
    BuiltinFeedbackCue haptic_cue = static_cast<BuiltinFeedbackCue>(1u);
    core::StrID custom_haptic_cue{};
};

struct NextGenBatchStats {
    core::u32 submitted_packets = 0u;
    core::u32 batch_count = 0u;
    core::u32 merged_packet_count = 0u;
};

struct NextGenShakeReport {
    core::Vec3 translation{0.0f};
    core::Vec3 rotation_euler_rad{0.0f};
    core::f32 effective_shake = 0.0f;
};

struct NextGenHapticReport {
    core::f32 low_freq = 0.0f;
    core::f32 high_freq = 0.0f;
    bool active = false;
};

struct NextGenFacialReport {
    core::f32 mouth_open = 0.0f;
    core::f32 blink_weight = 0.0f;
};

struct NextGenFrameReport {
    rhi::FeatureTier feature_tier = rhi::FeatureTier::Basic;
    ShadowBackendKind shadow_backend = ShadowBackendKind::None;
    Hd2dPostConfig effective_post{};
    NextGenBatchStats batch_stats{};
    FGCompileResult graph_stats{};
    NextGenShakeReport shake{};
    NextGenHapticReport haptic{};
    core::Vec3 weather_wind{0.0f};
    core::u32 live_gpu_particles = 0u;
    core::f32 peak_fire_luminance = 0.0f;
    core::f32 peak_water_height = 0.0f;
    bool cloth_socket_anchored = false;
    core::Vec3 cloth_pin_world{0.0f};
    NextGenFacialReport facial{};
    core::u64 frame_index = 0u;
    core::u32 optional_ticks = 0u;
};

class NextGenPipeline {
public:
    NextGenPipeline();
    ~NextGenPipeline();

    NextGenPipeline(NextGenPipeline&&) noexcept;
    NextGenPipeline& operator=(NextGenPipeline&&) noexcept;
    NextGenPipeline(const NextGenPipeline&) = delete;
    NextGenPipeline& operator=(const NextGenPipeline&) = delete;

    void BindExternalServices(VisualRegistry* visuals, FeedbackWorld* feedback) noexcept;
    void SetRumbleCallback(RumbleForwardFn callback);

    void Configure(const NextGenConfig& config);
    [[nodiscard]] const NextGenConfig& Config() const noexcept;

    void SetSubsystemMask(core::u32 mask);
    void EnableSubsystem(NextGenSubsystem subsystem);
    void DisableSubsystem(NextGenSubsystem subsystem) noexcept;
    [[nodiscard]] bool IsSubsystemEnabled(NextGenSubsystem subsystem) const noexcept;
    [[nodiscard]] core::u32 SubsystemMask() const noexcept;
    [[nodiscard]] core::usize ActiveSubsystemBytes() const noexcept;

    void ResolveMaterialBundle(const io::Vfs* vfs, core::StrView dev_root, core::StrView diffuse_path);
    [[nodiscard]] const MaterialMaps& ActiveMaterials() const noexcept;
    bool RegisterSkeletalAsset(core::StrID asset_id, SkeletalAsset asset, bool is_rig_2d = false);

    void BeginDrawBatch() noexcept;
    bool SubmitDrawPacket(const DrawPacket& packet);
    void TriggerCombatHit(const NextGenCombatHitEvent& hit) noexcept;
    void StepFrame(const NextGenFrameInputs& inputs);

    [[nodiscard]] FGCompileResult RebuildFrameGraph();
    [[nodiscard]] FGCompileResult CompileFrameGraph();
    [[nodiscard]] rhi::FrameStats ExecuteFrameGraph(rhi::Device& device);

    [[nodiscard]] rhi::FeatureTier ActiveTier() const noexcept;
    [[nodiscard]] ShadowBackendKind ActiveShadowBackend() const noexcept;
    [[nodiscard]] const Hd2dPostConfig& EffectivePostConfig() const noexcept;
    [[nodiscard]] const NextGenFrameReport& LastReport() const noexcept;
    [[nodiscard]] FrameGraph& Graph() noexcept;
    [[nodiscard]] const FrameGraph& Graph() const noexcept;

    // Non-allocating nullable accessors.
    [[nodiscard]] const DrawBatcher* TryBatcher() const noexcept;
    [[nodiscard]] const GpuParticleSystem* TryGpuParticles() const noexcept;
    [[nodiscard]] const CameraShake* TryShake() const noexcept;
    [[nodiscard]] const AnimGraph* TryAnimation() const noexcept;
    [[nodiscard]] const FacialRig* TryFacial() const noexcept;

    // Mutable accessors lazily enable and allocate the subsystem if currently disabled.
    [[nodiscard]] DrawBatcher& Batcher();
    [[nodiscard]] GpuParticleSystem& GpuParticles();
    [[nodiscard]] CameraShake& Shake();
    [[nodiscard]] AnimGraph& Animation();
    [[nodiscard]] FacialRig& Facial();
    [[nodiscard]] VisualRegistry& Visuals() noexcept;
    [[nodiscard]] FeedbackWorld& Feedback() noexcept;
    [[nodiscard]] const sim::anim::PoseBuffer& CurrentPose() const noexcept;

private:
    struct Impl;
    void ApplySubsystemMask();
    void EnsureVisualBackends();
    void StepVfxAndFeel(const NextGenFrameInputs& inputs, const core::Vec3& wind_vec) noexcept;
    void StepAnimClothAndFacial(const NextGenFrameInputs& inputs, const core::Vec3& wind_vec);

    core::HeapBox<Impl> m_impl;
};

} // namespace client
