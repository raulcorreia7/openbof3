#pragma once

// Client animation state graph with cross-fade blending, 1D/2D blend spaces,
// and normalized-phase notify dispatch over anim::PoseBuffer.

#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/anim.hpp>

#include <ankerl/unordered_dense.h>
#include <vector>

namespace client {

using core::f32;
using core::StrID;
using core::u8;
using core::usize;
using core::Vec2;

inline constexpr f32 kDefaultCrossFadeSec = 0.2f;

struct AnimNotify {
    StrID id{};
    f32 phase = 0.0f;
};

struct AnimNotifyEvent {
    StrID state_id{};
    StrID notify_id{};
    f32 phase = 0.0f;
};

struct BlendSample1D {
    f32 position = 0.0f;
    const anim::AnimClip* clip = nullptr;
};

struct BlendSample2D {
    Vec2 position{0.0f, 0.0f};
    const anim::AnimClip* clip = nullptr;
};

enum class AnimNodeKind : u8 {
    Clip,
    BlendSpace1D,
    BlendSpace2D,
};

struct AnimState {
    StrID id{};
    AnimNodeKind kind = AnimNodeKind::Clip;
    const anim::AnimClip* clip = nullptr;
    std::vector<BlendSample1D> samples_1d;
    std::vector<BlendSample2D> samples_2d;
    StrID param_x{};
    StrID param_y{};
    f32 speed = 1.0f;
    bool looping = true;
    std::vector<AnimNotify> notifies;
};

struct AnimTransition {
    StrID from_state{}; // empty matches any state
    StrID to_state{};
    f32 crossfade_duration = kDefaultCrossFadeSec;
    StrID trigger_param{};
    f32 min_phase = 0.0f;
};

class AnimGraph {
public:
    void AddState(AnimState state);
    void AddTransition(AnimTransition transition);
    bool SetInitialState(StrID state_id) noexcept;

    // Pre-allocates scratch pose buffers for zero-allocation Update() calls.
    void Prepare(const anim::SkeletonDesc& skeleton);

    void SetParam(StrID param_id, f32 value);
    [[nodiscard]] f32 Param(StrID param_id) const noexcept;

    bool CrossFadeTo(StrID target_state, f32 duration_sec = kDefaultCrossFadeSec) noexcept;

    void Update(const anim::SkeletonDesc& skeleton, f32 dt_sec, anim::PoseBuffer& out_pose,
                std::vector<AnimNotifyEvent>& out_notifies);

    [[nodiscard]] StrID CurrentState() const noexcept;
    [[nodiscard]] f32 CurrentPhase() const noexcept { return m_active_phase; }
    [[nodiscard]] bool IsTransitioning() const noexcept { return m_transitioning; }
    [[nodiscard]] f32 BlendAlpha() const noexcept { return m_blend_alpha; }

private:
    struct StateRuntime {
        AnimState def;
        f32 max_duration = 1.0f;
    };

    [[nodiscard]] usize FindStateIndex(StrID id) const noexcept;
    void EvaluateState(const anim::SkeletonDesc& skeleton, const StateRuntime& state, f32 phase,
                       anim::PoseBuffer& out_pose);
    void EvaluateBlendSpace1D(const anim::SkeletonDesc& skeleton, const StateRuntime& state, f32 phase,
                              anim::PoseBuffer& out_pose);
    void EvaluateBlendSpace2D(const anim::SkeletonDesc& skeleton, const StateRuntime& state, f32 phase,
                              anim::PoseBuffer& out_pose);
    static void EmitCrossedNotifies(const StateRuntime& state, f32 prev_phase, f32 next_phase, bool wrapped,
                                    std::vector<AnimNotifyEvent>& out_notifies);
    void TryAutoTransition() noexcept;

    std::vector<StateRuntime> m_states;
    std::vector<AnimTransition> m_transitions;
    ankerl::unordered_dense::map<StrID, f32> m_params;

    usize m_active_index = 0u;
    usize m_prev_index = 0u;
    bool m_has_active = false;
    bool m_transitioning = false;

    f32 m_active_phase = 0.0f;
    f32 m_prev_phase = 0.0f;
    f32 m_transition_elapsed = 0.0f;
    f32 m_transition_duration = kDefaultCrossFadeSec;
    f32 m_blend_alpha = 1.0f;

    anim::PoseBuffer m_active_pose;
    anim::PoseBuffer m_prev_pose;
    anim::PoseBuffer m_sample_pose_a;
    anim::PoseBuffer m_sample_pose_b;
    anim::PoseBuffer m_blend_accum;
};

} // namespace client
