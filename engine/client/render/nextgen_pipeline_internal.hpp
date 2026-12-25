#pragma once

#include <engine/client/anim_graph.hpp>
#include <engine/client/camera_shake.hpp>
#include <engine/client/draw_batcher.hpp>
#include <engine/client/facial_anim.hpp>
#include <engine/client/feedback_world.hpp>
#include <engine/client/gpu_particles.hpp>
#include <engine/client/material_maps.hpp>
#include <engine/client/nextgen_pipeline.hpp>
#include <engine/client/skeletal_rig.hpp>
#include <engine/client/visual_registry.hpp>
#include <engine/core/io/vfs.hpp>
#include <engine/core/rng.hpp>

#include <memory>
#include <vector>

namespace client {

struct NextGenPipeline::Impl {
    NextGenConfig config{};
    core::u32 subsystem_mask = kNextGenSubsystemsNone;
    rhi::FeatureTier active_tier = rhi::FeatureTier::Basic;
    ShadowBackendKind shadow_backend = ShadowBackendKind::None;
    Hd2dPostConfig effective_post{};
    MaterialMaps materials{};
    FrameGraph frame_graph{};
    FGCompileResult compile_result{};
    core::Xoshiro256PlusPlus rng{kDefaultNextGenSeed};

    std::unique_ptr<DrawBatcher> batcher{};
    std::unique_ptr<GpuParticleSystem> gpu_particles{};
    std::unique_ptr<CameraShake> camera_shake{};
    std::unique_ptr<AnimGraph> anim_graph{};
    std::unique_ptr<FacialRig> facial{};

    VisualRegistry owned_visuals{};
    FeedbackWorld owned_feedback{};
    VisualRegistry* visuals = nullptr;
    FeedbackWorld* feedback = nullptr;
    RumbleForwardFn rumble_callback{};
    std::shared_ptr<SkeletalVisualBackend> mesh3d_backend{};
    std::shared_ptr<SkeletalVisualBackend> rig2d_backend{};
    anim::PoseBuffer pose{};
    std::vector<AnimNotifyEvent> notify_scratch;
    core::u64 frame_index = 0u;
    NextGenFrameReport report{};

    Impl() : visuals(&owned_visuals), feedback(&owned_feedback) { notify_scratch.reserve(kDefaultNotifyReserve); }
};

} // namespace client
