#include <engine/client/feedback_world.hpp>

#include <algorithm>
#include <cmath>

namespace client {

namespace {

using namespace core::literals;

[[nodiscard]] f32 ClampFinite(f32 value, f32 lo, f32 hi) noexcept {
    if (!std::isfinite(value)) {
        return lo;
    }
    return std::clamp(value, lo, hi);
}

[[nodiscard]] FeedbackCueDef SanitizeCue(const FeedbackCueDef& def) noexcept {
    FeedbackCueDef out{};
    out.low_freq = ClampFinite(def.low_freq, 0.0f, 1.0f);
    out.high_freq = ClampFinite(def.high_freq, 0.0f, 1.0f);
    out.duration_sec = ClampFinite(def.duration_sec, 0.0f, kMaxFeedbackDurationSec);
    out.cooldown_sec = ClampFinite(def.cooldown_sec, 0.0f, kMaxFeedbackCooldownSec);
    out.priority = def.priority;
    out.triggers.left_resistance = ClampFinite(def.triggers.left_resistance, 0.0f, 1.0f);
    out.triggers.left_start = ClampFinite(def.triggers.left_start, 0.0f, 1.0f);
    out.triggers.right_resistance = ClampFinite(def.triggers.right_resistance, 0.0f, 1.0f);
    out.triggers.right_start = ClampFinite(def.triggers.right_start, 0.0f, 1.0f);
    out.attack_sec = ClampFinite(def.attack_sec, 0.0f, kMaxFeedbackDurationSec);
    out.sustain_sec = ClampFinite(def.sustain_sec, 0.0f, kMaxFeedbackDurationSec);
    out.decay_sec = ClampFinite(def.decay_sec, 0.0f, kMaxFeedbackDurationSec);
    out.sustain_level = ClampFinite(def.sustain_level, 0.0f, 1.0f);
    return out;
}

} // namespace

f32 EvalAdsrEnvelope(const FeedbackCueDef& def, f32 elapsed_sec) noexcept {
    if (!std::isfinite(elapsed_sec) || elapsed_sec < 0.0f) return 0.0f;
    const f32 atk = std::max(0.0f, def.attack_sec);
    const f32 sus = std::max(0.0f, def.sustain_sec);
    const f32 dec = std::max(0.0f, def.decay_sec);
    if (atk <= 0.0f && sus <= 0.0f && dec <= 0.0f) return elapsed_sec < def.duration_sec ? 1.0f : 0.0f;
    if (atk > 0.0f && elapsed_sec < atk) return elapsed_sec / atk;
    const f32 sus_level = std::clamp(def.sustain_level, 0.0f, 1.0f);
    const f32 sus_end = atk + sus;
    if (elapsed_sec < sus_end) return sus_level;
    const f32 dec_len = dec > 0.0f ? dec : std::max(0.0f, def.duration_sec - sus_end);
    if (dec_len > 0.0f && elapsed_sec < sus_end + dec_len)
        return sus_level * (1.0f - (elapsed_sec - sus_end) / dec_len);
    return 0.0f;
}

namespace {

void MergeTrigger(AdaptiveTriggerState& dst, const AdaptiveTriggerState& src, f32 scale) noexcept {
    const f32 lr = ClampFinite(src.left_resistance * scale, 0.0f, 1.0f);
    const f32 rr = ClampFinite(src.right_resistance * scale, 0.0f, 1.0f);
    if (lr > dst.left_resistance) {
        dst.left_resistance = lr;
        dst.left_start = src.left_start;
    }
    if (rr > dst.right_resistance) {
        dst.right_resistance = rr;
        dst.right_start = src.right_start;
    }
}

} // namespace

StrID BuiltinFeedbackCueId(BuiltinFeedbackCue cue) noexcept {
    switch (cue) {
    case BuiltinFeedbackCue::HitLight:
        return "hit_light"_id;
    case BuiltinFeedbackCue::HitCrit:
        return "hit_crit"_id;
    case BuiltinFeedbackCue::DragonRoar:
        return "dragon_roar"_id;
    case BuiltinFeedbackCue::FishingBite:
        return "fishing_bite"_id;
    case BuiltinFeedbackCue::UITick:
        return "ui_tick"_id;
    case BuiltinFeedbackCue::UIConfirm:
        return "ui_confirm"_id;
    case BuiltinFeedbackCue::UIError:
        return "ui_error"_id;
    }
    return {};
}

FeedbackWorld::FeedbackWorld() noexcept {
    struct BuiltinPreset {
        BuiltinFeedbackCue cue;
        FeedbackCueDef def;
    };
    const BuiltinPreset presets[] = {
        {BuiltinFeedbackCue::HitLight, {0.25f, 0.45f, 0.08f, 0.04f, 2u, {}}},
        {BuiltinFeedbackCue::HitCrit, {0.85f, 0.90f, 0.20f, 0.08f, 6u, {0.0f, 0.0f, 0.65f, 0.20f}}},
        {BuiltinFeedbackCue::DragonRoar, {1.00f, 0.55f, 0.65f, 0.25f, 8u, {0.80f, 0.10f, 0.80f, 0.10f}}},
        {BuiltinFeedbackCue::FishingBite, {0.35f, 0.80f, 0.18f, 0.10f, 5u, {0.0f, 0.0f, 0.75f, 0.35f}}},
        {BuiltinFeedbackCue::UITick, {0.05f, 0.20f, 0.025f, 0.025f, 1u, {}}},
        {BuiltinFeedbackCue::UIConfirm, {0.15f, 0.40f, 0.06f, 0.04f, 2u, {}}},
        {BuiltinFeedbackCue::UIError, {0.55f, 0.35f, 0.16f, 0.08f, 4u, {}}},
    };
    for (const BuiltinPreset& preset : presets) {
        (void)RegisterCue(BuiltinFeedbackCueId(preset.cue), preset.def);
    }
}

usize FeedbackWorld::FindCueIndex(StrID id) const noexcept {
    if (!id) {
        return m_cue_count;
    }
    for (usize i = 0u; i < m_cue_count; ++i) {
        if (m_cues[i].id == id) {
            return i;
        }
    }
    return m_cue_count;
}

bool FeedbackWorld::RegisterCue(StrID id, const FeedbackCueDef& def) noexcept {
    if (!id) {
        return false;
    }
    const usize idx = FindCueIndex(id);
    if (idx < m_cue_count) {
        m_cues[idx].def = SanitizeCue(def);
        return true;
    }
    if (m_cue_count >= kMaxFeedbackCues) {
        return false;
    }
    m_cues[m_cue_count] = CueSlot{.id = id, .def = SanitizeCue(def)};
    ++m_cue_count;
    return true;
}

void FeedbackWorld::SetMasterScale(f32 scale) noexcept {
    m_master_scale = ClampFinite(scale, 0.0f, 2.0f);
    RecomputeOutputs();
}

usize FeedbackWorld::FindOrAddDevice(u32 device_id) noexcept {
    usize free_idx = kMaxFeedbackDevices;
    for (usize i = 0u; i < kMaxFeedbackDevices; ++i) {
        if (m_devices[i].used && m_devices[i].device_id == device_id) {
            return i;
        }
        if (!m_devices[i].used && free_idx == kMaxFeedbackDevices) {
            free_idx = i;
        }
    }
    if (free_idx == kMaxFeedbackDevices) {
        return kMaxFeedbackDevices;
    }
    m_devices[free_idx] = DeviceSlot{
        .device_id = device_id, .scale = 1.0f, .used = true, .output = FeedbackDeviceOutput{.device_id = device_id}};
    return free_idx;
}

bool FeedbackWorld::SetDeviceScale(u32 device_id, f32 scale) noexcept {
    const usize idx = FindOrAddDevice(device_id);
    if (idx >= kMaxFeedbackDevices) {
        return false;
    }
    m_devices[idx].scale = ClampFinite(scale, 0.0f, 2.0f);
    RecomputeOutputs();
    return true;
}

bool FeedbackWorld::CheckAndStampCooldown(u32 device_id, StrID cue_id, f32 cooldown_sec) noexcept {
    usize free_idx = kMaxActiveFeedbackInstances;
    usize oldest_idx = 0u;
    for (usize i = 0u; i < kMaxActiveFeedbackInstances; ++i) {
        CooldownSlot& slot = m_cooldowns[i];
        if (slot.used && slot.device_id == device_id && slot.cue_id == cue_id) {
            if ((m_clock_sec - slot.last_trigger_sec) < static_cast<f64>(cooldown_sec)) {
                return false;
            }
            slot.last_trigger_sec = m_clock_sec;
            return true;
        }
        if (!slot.used && free_idx == kMaxActiveFeedbackInstances) {
            free_idx = i;
        }
        if (slot.used && slot.last_trigger_sec < m_cooldowns[oldest_idx].last_trigger_sec) {
            oldest_idx = i;
        }
    }
    const usize dst = free_idx < kMaxActiveFeedbackInstances ? free_idx : oldest_idx;
    m_cooldowns[dst] =
        CooldownSlot{.device_id = device_id, .cue_id = cue_id, .last_trigger_sec = m_clock_sec, .used = true};
    return true;
}

bool FeedbackWorld::Trigger(BuiltinFeedbackCue cue, u32 device_id, f32 gain) noexcept {
    return Trigger(BuiltinFeedbackCueId(cue), device_id, gain);
}

bool FeedbackWorld::Trigger(StrID cue_id, u32 device_id, f32 gain) noexcept {
    const usize cue_idx = FindCueIndex(cue_id);
    if (cue_idx >= m_cue_count) {
        return false;
    }
    const FeedbackCueDef& def = m_cues[cue_idx].def;
    const f32 env_dur = def.attack_sec + def.sustain_sec + def.decay_sec;
    const f32 total_dur = env_dur > 0.0f ? std::max(def.duration_sec, env_dur) : def.duration_sec;
    if (total_dur <= 0.0f) return false;
    if (!CheckAndStampCooldown(device_id, cue_id, def.cooldown_sec)) return false;
    if (FindOrAddDevice(device_id) >= kMaxFeedbackDevices) return false;
    const ActiveInstance inst{
        .device_id = device_id,
        .cue_id = cue_id,
        .def = def,
        .gain = ClampFinite(gain, 0.0f, 2.0f),
        .remaining_sec = total_dur,
        .elapsed_sec = 0.0f,
    };
    if (m_active_count < kMaxActiveFeedbackInstances) {
        m_active[m_active_count++] = inst;
        RecomputeOutputs();
        return true;
    }
    usize victim = 0u;
    for (usize i = 1u; i < m_active_count; ++i) {
        if (m_active[i].def.priority < m_active[victim].def.priority ||
            (m_active[i].def.priority == m_active[victim].def.priority &&
             m_active[i].remaining_sec < m_active[victim].remaining_sec))
            victim = i;
    }
    if (inst.def.priority < m_active[victim].def.priority) return false;
    m_active[victim] = inst;
    RecomputeOutputs();
    return true;
}

void FeedbackWorld::Update(f32 dt_seconds) noexcept {
    if (!std::isfinite(dt_seconds) || dt_seconds <= 0.0f) {
        return;
    }
    m_clock_sec += static_cast<f64>(dt_seconds);
    usize write_idx = 0u;
    for (usize i = 0u; i < m_active_count; ++i) {
        ActiveInstance& inst = m_active[i];
        inst.elapsed_sec += dt_seconds;
        inst.remaining_sec -= dt_seconds;
        if (inst.remaining_sec <= 0.0f) continue;
        if (write_idx != i) m_active[write_idx] = inst;
        ++write_idx;
    }
    m_active_count = write_idx;
    RecomputeOutputs();
}

void FeedbackWorld::RecomputeOutputs() noexcept {
    for (DeviceSlot& slot : m_devices) {
        if (slot.used) {
            slot.output = FeedbackDeviceOutput{.device_id = slot.device_id};
        }
    }
    for (usize i = 0u; i < m_active_count; ++i) {
        const ActiveInstance& inst = m_active[i];
        for (DeviceSlot& slot : m_devices) {
            if (!slot.used || slot.device_id != inst.device_id) {
                continue;
            }
            const f32 env = EvalAdsrEnvelope(inst.def, inst.elapsed_sec);
            const f32 scale = m_master_scale * slot.scale * inst.gain * env;
            if (scale <= 0.0f) {
                break;
            }
            slot.output.low_freq = std::max(slot.output.low_freq, ClampFinite(inst.def.low_freq * scale, 0.0f, 1.0f));
            slot.output.high_freq =
                std::max(slot.output.high_freq, ClampFinite(inst.def.high_freq * scale, 0.0f, 1.0f));
            MergeTrigger(slot.output.triggers, inst.def.triggers, scale);
            slot.output.active = slot.output.low_freq > 0.0f || slot.output.high_freq > 0.0f ||
                                 slot.output.triggers.left_resistance > 0.0f ||
                                 slot.output.triggers.right_resistance > 0.0f;
            break;
        }
    }
}

void FeedbackWorld::ClearActive() noexcept {
    m_active_count = 0u;
    RecomputeOutputs();
}

} // namespace client
