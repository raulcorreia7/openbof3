#include <engine/client/anim_graph.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace client {

namespace {

constexpr f32 kMinDuration = 1e-4f;
constexpr f32 kMinDistSq = 1e-6f;
constexpr f32 kTriggerThreshold = 0.5f;

[[nodiscard]] f32 ComputeMaxDuration(const AnimState& state) noexcept {
    f32 dur = 0.0f;
    if (state.clip) dur = std::max(dur, state.clip->duration);
    for (const auto& s : state.samples_1d) {
        if (s.clip) dur = std::max(dur, s.clip->duration);
    }
    for (const auto& s : state.samples_2d) {
        if (s.clip) dur = std::max(dur, s.clip->duration);
    }
    return dur > kMinDuration ? dur : 1.0f;
}

void CopyPose(const anim::PoseBuffer& src, anim::PoseBuffer& dst) {
    dst.local_transforms.resize(src.local_transforms.size());
    std::ranges::copy(src.local_transforms, dst.local_transforms.begin());
}

void FillRestPose(const anim::SkeletonDesc& skeleton, anim::PoseBuffer& out) {
    const usize n = skeleton.parent_indices.size();
    out.local_transforms.resize(n);
    for (usize i = 0u; i < n; ++i) {
        out.local_transforms[i] = i < skeleton.rest_pose.size() ? skeleton.rest_pose[i] : anim::JointTransform{};
    }
}

} // namespace

void AnimGraph::AddState(AnimState state) {
    StateRuntime rt{};
    rt.max_duration = ComputeMaxDuration(state);
    rt.def = std::move(state);
    const usize existing = FindStateIndex(rt.def.id);
    if (existing < m_states.size()) {
        m_states[existing] = std::move(rt);
        return;
    }
    m_states.push_back(std::move(rt));
    if (!m_has_active) {
        m_active_index = 0u;
        m_has_active = true;
    }
}

void AnimGraph::AddTransition(AnimTransition transition) {
    m_transitions.push_back(transition);
}

bool AnimGraph::SetInitialState(StrID state_id) noexcept {
    const usize idx = FindStateIndex(state_id);
    if (idx >= m_states.size()) return false;
    m_active_index = idx;
    m_prev_index = idx;
    m_has_active = true;
    m_transitioning = false;
    m_active_phase = 0.0f;
    m_prev_phase = 0.0f;
    m_blend_alpha = 1.0f;
    return true;
}

void AnimGraph::Prepare(const anim::SkeletonDesc& skeleton) {
    const usize n = skeleton.parent_indices.size();
    m_active_pose.local_transforms.reserve(n);
    m_prev_pose.local_transforms.reserve(n);
    m_sample_pose_a.local_transforms.reserve(n);
    m_sample_pose_b.local_transforms.reserve(n);
    m_blend_accum.local_transforms.reserve(n);
    FillRestPose(skeleton, m_active_pose);
    FillRestPose(skeleton, m_prev_pose);
    FillRestPose(skeleton, m_sample_pose_a);
    FillRestPose(skeleton, m_sample_pose_b);
    FillRestPose(skeleton, m_blend_accum);
}

void AnimGraph::SetParam(StrID param_id, f32 value) {
    const auto it = std::ranges::lower_bound(m_params, param_id.hash, {}, [](const auto& p) { return p.first.hash; });
    if (it != m_params.end() && it->first == param_id) {
        it->second = value;
        return;
    }
    m_params.emplace(it, param_id, value);
}

f32 AnimGraph::Param(StrID param_id) const noexcept {
    const auto it = std::ranges::lower_bound(m_params, param_id.hash, {}, [](const auto& p) { return p.first.hash; });
    return (it != m_params.end() && it->first == param_id) ? it->second : 0.0f;
}

bool AnimGraph::CrossFadeTo(StrID target_state, f32 duration_sec) noexcept {
    const usize idx = FindStateIndex(target_state);
    if (idx >= m_states.size()) return false;
    if (m_has_active && idx == m_active_index && !m_transitioning) return true;
    m_prev_index = m_active_index;
    m_prev_phase = m_active_phase;
    m_active_index = idx;
    m_active_phase = 0.0f;
    m_transition_elapsed = 0.0f;
    m_transition_duration = std::max(0.0f, duration_sec);
    m_transitioning = m_has_active && m_transition_duration > kMinDuration;
    m_blend_alpha = m_transitioning ? 0.0f : 1.0f;
    m_has_active = true;
    return true;
}

void AnimGraph::Update(const anim::SkeletonDesc& skeleton, f32 dt_sec, anim::PoseBuffer& out_pose,
                       std::vector<AnimNotifyEvent>& out_notifies) {
    out_notifies.clear();
    if (!m_has_active || m_states.empty()) {
        FillRestPose(skeleton, out_pose);
        return;
    }

    const f32 dt = std::max(0.0f, dt_sec);
    TryAutoTransition();

    const StateRuntime& active = m_states[m_active_index];
    const f32 prev_phase = m_active_phase;
    const f32 delta_phase = (dt * active.def.speed) / active.max_duration;
    f32 next_phase = prev_phase + delta_phase;
    bool wrapped = false;
    if (active.def.looping) {
        if (next_phase >= 1.0f) {
            next_phase = std::fmod(next_phase, 1.0f);
            wrapped = true;
        }
    } else {
        next_phase = std::clamp(next_phase, 0.0f, 1.0f);
    }
    m_active_phase = next_phase;

    EmitCrossedNotifies(active, prev_phase, next_phase, wrapped, out_notifies);
    EvaluateState(skeleton, active, m_active_phase, m_active_pose);

    if (m_transitioning) {
        const StateRuntime& prev = m_states[m_prev_index];
        const f32 prev_delta = (dt * prev.def.speed) / prev.max_duration;
        m_prev_phase = prev.def.looping ? std::fmod(m_prev_phase + prev_delta, 1.0f)
                                        : std::clamp(m_prev_phase + prev_delta, 0.0f, 1.0f);
        EvaluateState(skeleton, prev, m_prev_phase, m_prev_pose);
        m_transition_elapsed += dt;
        m_blend_alpha = std::clamp(m_transition_elapsed / m_transition_duration, 0.0f, 1.0f);
        anim::BlendPoses(m_prev_pose, m_active_pose, m_blend_alpha, out_pose);
        if (m_blend_alpha >= 1.0f) {
            m_transitioning = false;
        }
    } else {
        m_blend_alpha = 1.0f;
        CopyPose(m_active_pose, out_pose);
    }
}

StrID AnimGraph::CurrentState() const noexcept {
    if (!m_has_active || m_active_index >= m_states.size()) return {};
    return m_states[m_active_index].def.id;
}

usize AnimGraph::FindStateIndex(StrID id) const noexcept {
    for (usize i = 0u; i < m_states.size(); ++i) {
        if (m_states[i].def.id == id) return i;
    }
    return m_states.size();
}

void AnimGraph::EvaluateState(const anim::SkeletonDesc& skeleton, const StateRuntime& state, f32 phase,
                              anim::PoseBuffer& out_pose) {
    if (state.def.kind == AnimNodeKind::Clip) {
        if (state.def.clip) {
            anim::SampleClip(skeleton, *state.def.clip, phase * state.def.clip->duration, state.def.looping, out_pose);
        } else {
            FillRestPose(skeleton, out_pose);
        }
        return;
    }
    if (state.def.kind == AnimNodeKind::BlendSpace1D) {
        EvaluateBlendSpace1D(skeleton, state, phase, out_pose);
        return;
    }
    EvaluateBlendSpace2D(skeleton, state, phase, out_pose);
}

void AnimGraph::EvaluateBlendSpace1D(const anim::SkeletonDesc& skeleton, const StateRuntime& state, f32 phase,
                                     anim::PoseBuffer& out_pose) {
    const auto& samples = state.def.samples_1d;
    const f32 px = Param(state.def.param_x);
    usize lo = 0u;
    usize hi = 0u;
    bool found_lo = false;
    bool found_hi = false;
    for (usize i = 0u; i < samples.size(); ++i) {
        if (!samples[i].clip) continue;
        if (samples[i].position <= px && (!found_lo || samples[i].position > samples[lo].position)) {
            lo = i;
            found_lo = true;
        }
        if (samples[i].position >= px && (!found_hi || samples[i].position < samples[hi].position)) {
            hi = i;
            found_hi = true;
        }
    }
    if (!found_lo && !found_hi) {
        FillRestPose(skeleton, out_pose);
        return;
    }
    lo = found_lo ? lo : hi;
    hi = found_hi ? hi : lo;
    const anim::AnimClip& clip_a = *samples[lo].clip;
    anim::SampleClip(skeleton, clip_a, phase * clip_a.duration, state.def.looping, m_sample_pose_a);
    if (lo == hi) {
        CopyPose(m_sample_pose_a, out_pose);
        return;
    }
    const anim::AnimClip& clip_b = *samples[hi].clip;
    anim::SampleClip(skeleton, clip_b, phase * clip_b.duration, state.def.looping, m_sample_pose_b);
    const f32 span = samples[hi].position - samples[lo].position;
    const f32 alpha = span > kMinDuration ? std::clamp((px - samples[lo].position) / span, 0.0f, 1.0f) : 0.0f;
    anim::BlendPoses(m_sample_pose_a, m_sample_pose_b, alpha, out_pose);
}

void AnimGraph::EvaluateBlendSpace2D(const anim::SkeletonDesc& skeleton, const StateRuntime& state, f32 phase,
                                     anim::PoseBuffer& out_pose) {
    // 2D inverse-distance-squared weighted blend space.
    const Vec2 p{Param(state.def.param_x), Param(state.def.param_y)};
    f32 weight_sum = 0.0f;
    bool initialized = false;
    for (const auto& sample : state.def.samples_2d) {
        if (!sample.clip) continue;
        const f32 dist_sq = math::DistanceSq(p, sample.position);
        if (dist_sq <= kMinDistSq) {
            anim::SampleClip(skeleton, *sample.clip, phase * sample.clip->duration, state.def.looping, out_pose);
            return;
        }
        const f32 w = 1.0f / dist_sq;
        anim::SampleClip(skeleton, *sample.clip, phase * sample.clip->duration, state.def.looping, m_sample_pose_a);
        if (!initialized) {
            CopyPose(m_sample_pose_a, m_blend_accum);
            weight_sum = w;
            initialized = true;
        } else {
            weight_sum += w;
            anim::BlendPoses(m_blend_accum, m_sample_pose_a, w / weight_sum, m_sample_pose_b);
            CopyPose(m_sample_pose_b, m_blend_accum);
        }
    }
    if (initialized)
        CopyPose(m_blend_accum, out_pose);
    else
        FillRestPose(skeleton, out_pose);
}

void AnimGraph::EmitCrossedNotifies(const StateRuntime& state, f32 prev_phase, f32 next_phase, bool wrapped,
                                    std::vector<AnimNotifyEvent>& out_notifies) {
    for (const auto& notify : state.def.notifies) {
        const f32 np = std::clamp(notify.phase, 0.0f, 1.0f);
        const bool crossed = wrapped ? (np >= prev_phase || np <= next_phase) : (np > prev_phase && np <= next_phase);
        if (crossed) {
            out_notifies.push_back(AnimNotifyEvent{state.def.id, notify.id, np});
        }
    }
}

void AnimGraph::TryAutoTransition() noexcept {
    const StrID current = CurrentState();
    for (const auto& tr : m_transitions) {
        if (tr.from_state && tr.from_state != current) continue;
        if (tr.to_state == current) continue;
        if (tr.min_phase > 0.0f && m_active_phase < tr.min_phase) continue;
        if (tr.trigger_param && Param(tr.trigger_param) <= kTriggerThreshold) continue;
        if (!tr.trigger_param && tr.min_phase <= 0.0f) continue;
        CrossFadeTo(tr.to_state, tr.crossfade_duration);
        return;
    }
}

} // namespace client
