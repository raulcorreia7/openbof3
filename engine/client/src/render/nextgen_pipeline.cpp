#include <engine/client/nextgen_pipeline.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace client {

namespace {

[[nodiscard]] u32 ToRumbleDurationMs(f32 dt_sec) noexcept {
    if (!std::isfinite(dt_sec) || dt_sec <= 0.0f) return kMinRumbleDurationMs;
    const f32 ms = std::round(dt_sec * kMsPerSecond);
    return std::max<u32>(kMinRumbleDurationMs, static_cast<u32>(ms));
}

#ifdef ENGINE_HAS_NEXTGEN_FX
[[nodiscard]] bool SkyParamsChanged(WeatherKind a, f32 ia, f32 ha, WeatherKind b, f32 ib, f32 hb) noexcept {
    if (a != b) return true;
    return std::abs(ia - ib) > kWeatherParamEpsilon || std::abs(ha - hb) > kWeatherParamEpsilon;
}

[[nodiscard]] SmokeFireParams BuildSmokeFireParams(WeatherKind weather, f32 intensity, f32 wind_speed) noexcept {
    SmokeFireParams params{};
    if (weather == WeatherKind::Rain) {
        params.cooling_rate *= 1.0f + (kRainCoolingMultiplier - 1.0f) * std::clamp(intensity, 0.0f, 1.0f);
    }
    params.vorticity_eps += wind_speed * kDefaultWindVorticityScale;
    return params;
}
#endif

} // namespace

NextGenPipeline::NextGenPipeline()
    : m_rng(kDefaultNextGenSeed), m_visuals(&m_owned_visuals), m_feedback(&m_owned_feedback) {
    m_notify_scratch.reserve(kDefaultNotifyReserve);
}

void NextGenPipeline::BindExternalServices(VisualRegistry* visuals, FeedbackWorld* feedback) noexcept {
    m_visuals = visuals != nullptr ? visuals : &m_owned_visuals;
    m_feedback = feedback != nullptr ? feedback : &m_owned_feedback;
    if (m_mesh3d_backend) (void)m_visuals->RegisterBackend(m_mesh3d_backend, kMesh3dBackendPriority);
    if (m_rig2d_backend) (void)m_visuals->RegisterBackend(m_rig2d_backend, kRig2dBackendPriority);
}

void NextGenPipeline::SetRumbleCallback(RumbleForwardFn callback) {
    m_rumble_callback = std::move(callback);
}

VisualRegistry& NextGenPipeline::Visuals() noexcept {
    return m_visuals != nullptr ? *m_visuals : m_owned_visuals;
}

FeedbackWorld& NextGenPipeline::Feedback() noexcept {
    return m_feedback != nullptr ? *m_feedback : m_owned_feedback;
}

void NextGenPipeline::EnsureVisualBackends() {
    auto& registry = Visuals();
    if (!m_mesh3d_backend) {
        m_mesh3d_backend = std::make_shared<SkeletalVisualBackend>(VisualKind::Mesh3D, "nextgen_mesh3d");
        (void)registry.RegisterBackend(m_mesh3d_backend, kMesh3dBackendPriority);
    }
    if (!m_rig2d_backend) {
        m_rig2d_backend = std::make_shared<SkeletalVisualBackend>(VisualKind::Rig2D, "nextgen_rig2d");
        (void)registry.RegisterBackend(m_rig2d_backend, kRig2dBackendPriority);
    }
}

void NextGenPipeline::Configure(const NextGenConfig& config) {
    m_config = config;
    m_rng = core::Xoshiro256PlusPlus{config.rng_seed};
    m_active_tier = rhi::ClassifyFeatureTier(config.caps);
    m_shadow_backend = SelectShadowBackend(m_active_tier);
    m_effective_post = ResolveEffectivePostConfig(MakeHd2dPostPreset(config.post_preset), config.caps);
    m_subsystem_mask = config.subsystem_mask & kNextGenSubsystemsAll;
    m_last_sky_intensity = -1.0f;
    m_last_sky_hour = -1.0f;
    ApplySubsystemMask();
    (void)RebuildFrameGraph();
    m_frame_index = 0u;
    m_report = NextGenFrameReport{};
    m_report.feature_tier = m_active_tier;
    m_report.shadow_backend = m_shadow_backend;
    m_report.effective_post = m_effective_post;
#ifdef ENGINE_HAS_NEXTGEN_FX
    m_report.gi_outputs = m_gi_outputs;
#endif
    m_report.graph_stats = m_compile_result;
}

void NextGenPipeline::ResolveMaterialBundle(const io::Vfs* vfs, StrView dev_root, StrView diffuse_path) {
    if (!IsSubsystemEnabled(NextGenSubsystem::MaterialMaps)) return;
    m_materials = ResolveMaterialMaps(vfs, dev_root, diffuse_path);
}

#ifdef ENGINE_HAS_NEXTGEN_FX
void NextGenPipeline::SetLightmap(Opt<LightmapSet> lightmap) {
    if (!IsSubsystemEnabled(NextGenSubsystem::Lightmaps) || !lightmap.has_value()) {
        m_lightmap.reset();
        return;
    }
    m_lightmap = std::make_unique<LightmapSet>(std::move(*lightmap));
}

Vec3 NextGenPipeline::EvaluateIndirectIrradiance(Vec2 lightmap_uv, Vec3 world_normal) const noexcept {
    const Vec3 sky_irradiance = m_sky_probe ? m_sky_probe->EvaluateDiffuseIrradiance(world_normal) : Vec3{0.0f};
    if (m_lightmap && m_lightmap->IsValid()) {
        return m_lightmap->EvaluateBlendedIrradiance(lightmap_uv, world_normal, sky_irradiance);
    }
    return sky_irradiance;
}
#endif

bool NextGenPipeline::RegisterSkeletalAsset(StrID asset_id, SkeletalAsset asset, bool is_rig_2d) {
    EnsureVisualBackends();
    auto& backend = is_rig_2d ? m_rig2d_backend : m_mesh3d_backend;
    if (!backend->RegisterAsset(asset_id, std::move(asset))) return false;
    const auto preferred = is_rig_2d ? std::array{VisualKind::Rig2D} : std::array{VisualKind::Mesh3D};
    return Visuals().ResolveAsset(asset_id, preferred).has_value();
}

void NextGenPipeline::BeginDrawBatch() noexcept {
    if (m_batcher) m_batcher->BeginFrame();
}

bool NextGenPipeline::SubmitDrawPacket(const DrawPacket& packet) {
    return m_batcher && m_batcher->Submit(packet);
}

void NextGenPipeline::TriggerCombatHit(const NextGenCombatHitEvent& hit) noexcept {
    if (m_camera_shake) {
        m_camera_shake->AddTrauma(hit.trauma);
        m_camera_shake->AddRecoilImpulse(hit.recoil_dir, hit.recoil_magnitude);
    }
    if (m_gpu_particles && hit.spark_burst_count > 0u) {
        m_gpu_particles->SetSocketTransform(hit.world_pos, -hit.recoil_dir);
        m_gpu_particles->QueueBurst(hit.spark_burst_count);
    }
#ifdef ENGINE_HAS_NEXTGEN_FX
    if (m_smoke_fire && m_smoke_fire->Width() > 0u && m_smoke_fire->Height() > 0u) {
        m_smoke_fire->InjectSource(m_smoke_fire->Width() / 2u, m_smoke_fire->Height() / 2u, hit.fire_fuel,
                                   hit.fire_temp_kelvin, hit.fire_soot);
    }
    if (m_water && m_water->Width() > 0u && m_water->Height() > 0u && hit.water_ripple_strength != 0.0f) {
        m_water->AddImpulse(m_water->Width() / 2u, m_water->Height() / 2u, hit.water_ripple_strength);
    }
#endif
    if (IsSubsystemEnabled(NextGenSubsystem::Feedback)) {
        auto& fb = Feedback();
        if (hit.custom_haptic_cue) {
            (void)fb.Trigger(hit.custom_haptic_cue, hit.device_id, hit.haptic_gain);
        } else {
            (void)fb.Trigger(hit.haptic_cue, hit.device_id, hit.haptic_gain);
        }
    }
}

#ifdef ENGINE_HAS_NEXTGEN_FX
void NextGenPipeline::UpdateSkyIfNeeded(WeatherKind weather, f32 intensity, f32 time_of_day_hours) noexcept {
    if (!m_sky_probe) return;
    if (!SkyParamsChanged(m_last_sky_weather, m_last_sky_intensity, m_last_sky_hour, weather, intensity,
                          time_of_day_hours)) {
        return;
    }
    m_last_sky_weather = weather;
    m_last_sky_intensity = intensity;
    m_last_sky_hour = time_of_day_hours;
    m_sky_probe->ConfigureTimeOfDay(time_of_day_hours, weather, intensity);
}
#endif

void NextGenPipeline::StepVfxAndFeel(const NextGenFrameInputs& inputs, const Vec3& wind_vec) noexcept {
    if (m_gpu_particles) {
        m_gpu_particles->Step(inputs.dt_sec, m_rng, inputs.particle_depth);
        m_report.live_gpu_particles = m_gpu_particles->LiveCount();
        ++m_report.optional_ticks;
    } else {
        m_report.live_gpu_particles = 0u;
    }
#ifdef ENGINE_HAS_NEXTGEN_FX
    if (m_water && m_water->Width() > 0u && m_water->Height() > 0u) {
        m_water->Step(inputs.dt_sec);
        m_report.peak_water_height = m_water->PeakAbsHeight();
        ++m_report.optional_ticks;
    } else {
        m_report.peak_water_height = 0.0f;
    }
    if (m_smoke_fire && m_smoke_fire->Width() > 0u && m_smoke_fire->Height() > 0u) {
        m_smoke_fire->Step(inputs.dt_sec,
                           BuildSmokeFireParams(inputs.weather, inputs.weather_intensity, math::Length(wind_vec)));
        m_report.peak_fire_luminance = m_smoke_fire->PeakEmissionLuminance();
        ++m_report.optional_ticks;
    } else {
        m_report.peak_fire_luminance = 0.0f;
    }
#else
    (void)wind_vec;
    m_report.peak_water_height = 0.0f;
    m_report.peak_fire_luminance = 0.0f;
#endif
    if (m_camera_shake) {
        m_camera_shake->SetScreenShakeScale(inputs.screen_shake_scale);
        m_camera_shake->Update(inputs.dt_sec);
        m_report.shake = m_camera_shake->Sample();
        ++m_report.optional_ticks;
    } else {
        m_report.shake = {};
    }
    if (IsSubsystemEnabled(NextGenSubsystem::Feedback)) {
        auto& fb = Feedback();
        if (inputs.update_feedback) fb.Update(inputs.dt_sec);
        const FeedbackDeviceOutput haptic = fb.DeviceOutput(inputs.haptic_device_id);
        if (haptic.active && m_rumble_callback) {
            m_rumble_callback(NextGenRumbleEvent{inputs.haptic_device_id, haptic.low_freq, haptic.high_freq,
                                                 ToRumbleDurationMs(inputs.dt_sec)});
        }
        m_report.haptic = haptic;
        ++m_report.optional_ticks;
    } else {
        m_report.haptic = {};
    }
}

void NextGenPipeline::StepAnimClothAndFacial(const NextGenFrameInputs& inputs, const Vec3& wind_vec) {
    if (m_anim_graph && inputs.anim_skeleton != nullptr) {
        m_anim_graph->Update(*inputs.anim_skeleton, inputs.dt_sec, m_pose, m_notify_scratch);
        ++m_report.optional_ticks;
    }
    m_report.cloth_socket_anchored = false;
#ifdef ENGINE_HAS_NEXTGEN_FX
    if (m_cloth) {
        if (inputs.active_visual_asset && inputs.active_cloth_socket) {
            const f32 phase = m_anim_graph ? m_anim_graph->CurrentPhase() : 0.0f;
            if (const auto xform =
                    Visuals().SampleSocket(inputs.active_visual_asset, inputs.active_cloth_socket, phase)) {
                m_cloth->SetSocketTransform(inputs.active_cloth_socket, *xform);
                m_report.cloth_socket_anchored = true;
                m_report.cloth_pin_world = xform->position;
            }
        }
        m_cloth->Step(inputs.dt_sec, wind_vec, inputs.owner_velocity);
        ++m_report.optional_ticks;
    }
#else
    (void)wind_vec;
#endif
    if (m_facial) {
        m_facial->Update(inputs.dt_sec);
        m_report.facial = m_facial->State();
        ++m_report.optional_ticks;
    } else {
        m_report.facial = {};
    }
}

void NextGenPipeline::StepFrame(const NextGenFrameInputs& inputs) {
    ++m_frame_index;
    m_report.optional_ticks = 0u;
    if (m_subsystem_mask == kNextGenSubsystemsNone) {
        m_report.batch_stats = {};
#ifdef ENGINE_HAS_NEXTGEN_FX
        m_report.vsm_stats = {};
#endif
        m_report.shake = {};
        m_report.haptic = {};
        m_report.weather_wind = Vec3{0.0f};
        m_report.live_gpu_particles = 0u;
        m_report.peak_fire_luminance = 0.0f;
        m_report.peak_water_height = 0.0f;
        m_report.cloth_socket_anchored = false;
        m_report.facial = {};
        m_report.frame_index = m_frame_index;
        return;
    }
#ifdef ENGINE_HAS_NEXTGEN_FX
    UpdateSkyIfNeeded(inputs.weather, inputs.weather_intensity, inputs.time_of_day_hours);
#endif
    const WeatherPreset preset = MakeWeatherPreset(inputs.weather, inputs.weather_intensity);
    const Vec3 wind_vec{preset.wind_x, 0.0f, preset.wind_z};
    if (m_batcher) {
        m_report.batch_stats = m_batcher->Build(m_config.caps);
        ++m_report.optional_ticks;
    } else {
        m_report.batch_stats = {};
    }
#ifdef ENGINE_HAS_NEXTGEN_FX
    if (m_vsm && m_vsm->Enabled()) {
        m_vsm->BeginFrame(m_frame_index);
        m_vsm->UpdateClipmapCenter(inputs.focus_world_pos);
        m_report.vsm_stats = m_vsm->Stats();
        ++m_report.optional_ticks;
    } else {
        m_report.vsm_stats = {};
    }
#endif
    StepVfxAndFeel(inputs, wind_vec);
    StepAnimClothAndFacial(inputs, wind_vec);
    m_report.feature_tier = m_active_tier;
    m_report.shadow_backend = m_shadow_backend;
    m_report.effective_post = m_effective_post;
#ifdef ENGINE_HAS_NEXTGEN_FX
    m_report.gi_outputs = m_gi_outputs;
#endif
    m_report.graph_stats = m_compile_result;
    m_report.weather_wind = wind_vec;
    m_report.frame_index = m_frame_index;
}

} // namespace client
