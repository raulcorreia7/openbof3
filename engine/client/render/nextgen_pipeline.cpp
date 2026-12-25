#include "nextgen_pipeline_internal.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace client {

namespace {

[[nodiscard]] core::u32 ToRumbleDurationMs(core::f32 dt_sec) noexcept {
    if (!std::isfinite(dt_sec) || dt_sec <= 0.0f) return kMinRumbleDurationMs;
    const core::f32 ms = std::round(dt_sec * kMsPerSecond);
    return std::max<core::u32>(kMinRumbleDurationMs, static_cast<core::u32>(ms));
}

} // namespace

NextGenPipeline::NextGenPipeline() : m_impl(core::MakeHeapBox<Impl>()) {}
NextGenPipeline::~NextGenPipeline() = default;
NextGenPipeline::NextGenPipeline(NextGenPipeline&&) noexcept = default;
NextGenPipeline& NextGenPipeline::operator=(NextGenPipeline&&) noexcept = default;

const NextGenConfig& NextGenPipeline::Config() const noexcept {
    return m_impl->config;
}
core::u32 NextGenPipeline::SubsystemMask() const noexcept {
    return m_impl->subsystem_mask;
}
const MaterialMaps& NextGenPipeline::ActiveMaterials() const noexcept {
    return m_impl->materials;
}
rhi::FeatureTier NextGenPipeline::ActiveTier() const noexcept {
    return m_impl->active_tier;
}
ShadowBackendKind NextGenPipeline::ActiveShadowBackend() const noexcept {
    return m_impl->shadow_backend;
}
const Hd2dPostConfig& NextGenPipeline::EffectivePostConfig() const noexcept {
    return m_impl->effective_post;
}
const NextGenFrameReport& NextGenPipeline::LastReport() const noexcept {
    return m_impl->report;
}
FrameGraph& NextGenPipeline::Graph() noexcept {
    return m_impl->frame_graph;
}
const FrameGraph& NextGenPipeline::Graph() const noexcept {
    return m_impl->frame_graph;
}
const sim::anim::PoseBuffer& NextGenPipeline::CurrentPose() const noexcept {
    return m_impl->pose;
}

void NextGenPipeline::BindExternalServices(VisualRegistry* visuals, FeedbackWorld* feedback) noexcept {
    m_impl->visuals = visuals != nullptr ? visuals : &m_impl->owned_visuals;
    m_impl->feedback = feedback != nullptr ? feedback : &m_impl->owned_feedback;
    if (m_impl->mesh3d_backend) (void)m_impl->visuals->RegisterBackend(m_impl->mesh3d_backend, kMesh3dBackendPriority);
    if (m_impl->rig2d_backend) (void)m_impl->visuals->RegisterBackend(m_impl->rig2d_backend, kRig2dBackendPriority);
}

void NextGenPipeline::SetRumbleCallback(RumbleForwardFn callback) {
    m_impl->rumble_callback = std::move(callback);
}

VisualRegistry& NextGenPipeline::Visuals() noexcept {
    return m_impl->visuals != nullptr ? *m_impl->visuals : m_impl->owned_visuals;
}

FeedbackWorld& NextGenPipeline::Feedback() noexcept {
    return m_impl->feedback != nullptr ? *m_impl->feedback : m_impl->owned_feedback;
}

void NextGenPipeline::EnsureVisualBackends() {
    auto& registry = Visuals();
    if (!m_impl->mesh3d_backend) {
        m_impl->mesh3d_backend = std::make_shared<SkeletalVisualBackend>(VisualKind::Mesh3D, "nextgen_mesh3d");
        (void)registry.RegisterBackend(m_impl->mesh3d_backend, kMesh3dBackendPriority);
    }
    if (!m_impl->rig2d_backend) {
        m_impl->rig2d_backend = std::make_shared<SkeletalVisualBackend>(VisualKind::Rig2D, "nextgen_rig2d");
        (void)registry.RegisterBackend(m_impl->rig2d_backend, kRig2dBackendPriority);
    }
}

void NextGenPipeline::Configure(const NextGenConfig& config) {
    m_impl->config = config;
    m_impl->rng = core::Xoshiro256PlusPlus{config.rng_seed};
    m_impl->active_tier = rhi::ClassifyFeatureTier(config.caps);
    m_impl->shadow_backend = SelectShadowBackend(m_impl->active_tier);
    m_impl->effective_post = ResolveEffectivePostConfig(MakeHd2dPostPreset(config.post_preset), config.caps);
    m_impl->subsystem_mask = config.subsystem_mask & kNextGenSubsystemsAll;
    ApplySubsystemMask();
    (void)RebuildFrameGraph();
    m_impl->frame_index = 0u;
    m_impl->report = NextGenFrameReport{};
    m_impl->report.feature_tier = m_impl->active_tier;
    m_impl->report.shadow_backend = m_impl->shadow_backend;
    m_impl->report.effective_post = m_impl->effective_post;
    m_impl->report.graph_stats = m_impl->compile_result;
}

void NextGenPipeline::ResolveMaterialBundle(const io::Vfs* vfs, core::StrView dev_root, core::StrView diffuse_path) {
    if (!IsSubsystemEnabled(NextGenSubsystem::MaterialMaps)) return;
    m_impl->materials = ResolveMaterialMaps(vfs, dev_root, diffuse_path);
}

bool NextGenPipeline::RegisterSkeletalAsset(core::StrID asset_id, SkeletalAsset asset, bool is_rig_2d) {
    EnsureVisualBackends();
    auto& backend = is_rig_2d ? m_impl->rig2d_backend : m_impl->mesh3d_backend;
    if (!backend->RegisterAsset(asset_id, std::move(asset))) return false;
    const auto preferred = is_rig_2d ? std::array{VisualKind::Rig2D} : std::array{VisualKind::Mesh3D};
    return Visuals().ResolveAsset(asset_id, preferred).has_value();
}

void NextGenPipeline::BeginDrawBatch() noexcept {
    if (m_impl->batcher) m_impl->batcher->BeginFrame();
}

bool NextGenPipeline::SubmitDrawPacket(const DrawPacket& packet) {
    return m_impl->batcher && m_impl->batcher->Submit(packet);
}

void NextGenPipeline::TriggerCombatHit(const NextGenCombatHitEvent& hit) noexcept {
    if (m_impl->camera_shake) {
        m_impl->camera_shake->AddTrauma(hit.trauma);
        m_impl->camera_shake->AddRecoilImpulse(hit.recoil_dir, hit.recoil_magnitude);
    }
    if (m_impl->gpu_particles && hit.spark_burst_count > 0u) {
        m_impl->gpu_particles->SetSocketTransform(hit.world_pos, -hit.recoil_dir);
        m_impl->gpu_particles->QueueBurst(hit.spark_burst_count);
    }
    if (IsSubsystemEnabled(NextGenSubsystem::Feedback)) {
        auto& fb = Feedback();
        if (hit.custom_haptic_cue) {
            (void)fb.Trigger(hit.custom_haptic_cue, hit.device_id, hit.haptic_gain);
        } else {
            (void)fb.Trigger(hit.haptic_cue, hit.device_id, hit.haptic_gain);
        }
    }
}

void NextGenPipeline::StepVfxAndFeel(const NextGenFrameInputs& inputs, const core::Vec3& wind_vec) noexcept {
    (void)wind_vec;
    if (m_impl->gpu_particles) {
        m_impl->gpu_particles->Step(inputs.dt_sec, m_impl->rng, inputs.particle_depth);
        m_impl->report.live_gpu_particles = m_impl->gpu_particles->LiveCount();
        ++m_impl->report.optional_ticks;
    } else {
        m_impl->report.live_gpu_particles = 0u;
    }
    m_impl->report.peak_water_height = 0.0f;
    m_impl->report.peak_fire_luminance = 0.0f;
    if (m_impl->camera_shake) {
        m_impl->camera_shake->SetScreenShakeScale(inputs.screen_shake_scale);
        m_impl->camera_shake->Update(inputs.dt_sec);
        const auto s = m_impl->camera_shake->Sample();
        m_impl->report.shake = {s.translation, s.rotation_euler_rad, s.effective_shake};
        ++m_impl->report.optional_ticks;
    } else {
        m_impl->report.shake = {};
    }
    if (IsSubsystemEnabled(NextGenSubsystem::Feedback)) {
        auto& fb = Feedback();
        if (inputs.update_feedback) fb.Update(inputs.dt_sec);
        const FeedbackDeviceOutput haptic = fb.DeviceOutput(inputs.haptic_device_id);
        if (haptic.active && m_impl->rumble_callback) {
            m_impl->rumble_callback(NextGenRumbleEvent{inputs.haptic_device_id, haptic.low_freq, haptic.high_freq,
                                                       ToRumbleDurationMs(inputs.dt_sec)});
        }
        m_impl->report.haptic = {haptic.low_freq, haptic.high_freq, haptic.active};
        ++m_impl->report.optional_ticks;
    } else {
        m_impl->report.haptic = {};
    }
}

void NextGenPipeline::StepAnimClothAndFacial(const NextGenFrameInputs& inputs, const core::Vec3& wind_vec) {
    (void)wind_vec;
    if (m_impl->anim_graph && inputs.anim_skeleton != nullptr) {
        m_impl->anim_graph->Update(*inputs.anim_skeleton, inputs.dt_sec, m_impl->pose, m_impl->notify_scratch);
        ++m_impl->report.optional_ticks;
    }
    m_impl->report.cloth_socket_anchored = false;
    if (m_impl->facial) {
        m_impl->facial->Update(inputs.dt_sec);
        const auto st = m_impl->facial->State();
        m_impl->report.facial = {st.mouth_open, st.blink_weight};
        ++m_impl->report.optional_ticks;
    } else {
        m_impl->report.facial = {};
    }
}

void NextGenPipeline::StepFrame(const NextGenFrameInputs& inputs) {
    ++m_impl->frame_index;
    m_impl->report.optional_ticks = 0u;
    if (m_impl->subsystem_mask == kNextGenSubsystemsNone) {
        m_impl->report.batch_stats = {};
        m_impl->report.shake = {};
        m_impl->report.haptic = {};
        m_impl->report.weather_wind = core::Vec3{0.0f};
        m_impl->report.live_gpu_particles = 0u;
        m_impl->report.peak_fire_luminance = 0.0f;
        m_impl->report.peak_water_height = 0.0f;
        m_impl->report.cloth_socket_anchored = false;
        m_impl->report.facial = {};
        m_impl->report.frame_index = m_impl->frame_index;
        return;
    }
    const WeatherPreset preset = MakeWeatherPreset(inputs.weather, inputs.weather_intensity);
    const core::Vec3 wind_vec{preset.wind_x, 0.0f, preset.wind_z};
    if (m_impl->batcher) {
        const auto bs = m_impl->batcher->Build(m_impl->config.caps);
        m_impl->report.batch_stats = {bs.submitted_packets, bs.batch_count, bs.merged_packet_count};
        ++m_impl->report.optional_ticks;
    } else {
        m_impl->report.batch_stats = {};
    }
    StepVfxAndFeel(inputs, wind_vec);
    StepAnimClothAndFacial(inputs, wind_vec);
    m_impl->report.feature_tier = m_impl->active_tier;
    m_impl->report.shadow_backend = m_impl->shadow_backend;
    m_impl->report.effective_post = m_impl->effective_post;
    m_impl->report.graph_stats = m_impl->compile_result;
    m_impl->report.weather_wind = wind_vec;
    m_impl->report.frame_index = m_impl->frame_index;
}

} // namespace client
