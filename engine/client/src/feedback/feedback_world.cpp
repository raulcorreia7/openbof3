#include <engine/client/feedback_world.hpp>

#include <algorithm>
#include <cmath>

namespace client {

namespace {

using namespace core::literals;

[[nodiscard]] f32 clamp_finite(f32 value, f32 lo, f32 hi) noexcept {
    if (!std::isfinite(value)) {
        return lo;
    }
    return std::clamp(value, lo, hi);
}

[[nodiscard]] FeedbackCueDef sanitize_cue(const FeedbackCueDef& def) noexcept {
    FeedbackCueDef out{};
    out.low_freq = clamp_finite(def.low_freq, 0.0f, 1.0f);
    out.high_freq = clamp_finite(def.high_freq, 0.0f, 1.0f);
    out.duration_sec = clamp_finite(def.duration_sec, 0.0f, 10.0f);
    out.cooldown_sec = clamp_finite(def.cooldown_sec, 0.0f, 10.0f);
    out.priority = def.priority;
    out.triggers.left_resistance = clamp_finite(def.triggers.left_resistance, 0.0f, 1.0f);
    out.triggers.left_start = clamp_finite(def.triggers.left_start, 0.0f, 1.0f);
    out.triggers.right_resistance = clamp_finite(def.triggers.right_resistance, 0.0f, 1.0f);
    out.triggers.right_start = clamp_finite(def.triggers.right_start, 0.0f, 1.0f);
    return out;
}

void merge_trigger(AdaptiveTriggerState& dst, const AdaptiveTriggerState& src, f32 scale) noexcept {
    const f32 lr = clamp_finite(src.left_resistance * scale, 0.0f, 1.0f);
    const f32 rr = clamp_finite(src.right_resistance * scale, 0.0f, 1.0f);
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

StrID builtin_feedback_cue_id(BuiltinFeedbackCue cue) noexcept {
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
        (void)register_cue(builtin_feedback_cue_id(preset.cue), preset.def);
    }
}

usize FeedbackWorld::find_cue_index(StrID id) const noexcept {
    if (!id) {
        return cue_count_;
    }
    for (usize i = 0u; i < cue_count_; ++i) {
        if (cues_[i].id == id) {
            return i;
        }
    }
    return cue_count_;
}

bool FeedbackWorld::register_cue(StrID id, const FeedbackCueDef& def) noexcept {
    if (!id) {
        return false;
    }
    const usize idx = find_cue_index(id);
    if (idx < cue_count_) {
        cues_[idx].def = sanitize_cue(def);
        return true;
    }
    if (cue_count_ >= kMaxFeedbackCues) {
        return false;
    }
    cues_[cue_count_] = CueSlot{.id = id, .def = sanitize_cue(def)};
    ++cue_count_;
    return true;
}

const FeedbackCueDef* FeedbackWorld::find_cue(StrID id) const noexcept {
    const usize idx = find_cue_index(id);
    return idx < cue_count_ ? &cues_[idx].def : nullptr;
}

void FeedbackWorld::set_master_scale(f32 scale) noexcept {
    master_scale_ = clamp_finite(scale, 0.0f, 2.0f);
    recompute_outputs();
}

usize FeedbackWorld::find_or_add_device(u32 device_id) noexcept {
    usize free_idx = kMaxFeedbackDevices;
    for (usize i = 0u; i < kMaxFeedbackDevices; ++i) {
        if (devices_[i].used && devices_[i].device_id == device_id) {
            return i;
        }
        if (!devices_[i].used && free_idx == kMaxFeedbackDevices) {
            free_idx = i;
        }
    }
    if (free_idx == kMaxFeedbackDevices) {
        return kMaxFeedbackDevices;
    }
    devices_[free_idx] = DeviceSlot{
        .device_id = device_id, .scale = 1.0f, .used = true, .output = FeedbackDeviceOutput{.device_id = device_id}};
    return free_idx;
}

bool FeedbackWorld::set_device_scale(u32 device_id, f32 scale) noexcept {
    const usize idx = find_or_add_device(device_id);
    if (idx >= kMaxFeedbackDevices) {
        return false;
    }
    devices_[idx].scale = clamp_finite(scale, 0.0f, 2.0f);
    recompute_outputs();
    return true;
}

f32 FeedbackWorld::device_scale(u32 device_id) const noexcept {
    for (const DeviceSlot& slot : devices_) {
        if (slot.used && slot.device_id == device_id) {
            return slot.scale;
        }
    }
    return 1.0f;
}

bool FeedbackWorld::check_and_stamp_cooldown(u32 device_id, StrID cue_id, f32 cooldown_sec) noexcept {
    usize free_idx = kMaxActiveFeedbackInstances;
    usize oldest_idx = 0u;
    for (usize i = 0u; i < kMaxActiveFeedbackInstances; ++i) {
        CooldownSlot& slot = cooldowns_[i];
        if (slot.used && slot.device_id == device_id && slot.cue_id == cue_id) {
            if ((clock_sec_ - slot.last_trigger_sec) < static_cast<f64>(cooldown_sec)) {
                return false;
            }
            slot.last_trigger_sec = clock_sec_;
            return true;
        }
        if (!slot.used && free_idx == kMaxActiveFeedbackInstances) {
            free_idx = i;
        }
        if (slot.used && slot.last_trigger_sec < cooldowns_[oldest_idx].last_trigger_sec) {
            oldest_idx = i;
        }
    }
    const usize dst = free_idx < kMaxActiveFeedbackInstances ? free_idx : oldest_idx;
    cooldowns_[dst] =
        CooldownSlot{.device_id = device_id, .cue_id = cue_id, .last_trigger_sec = clock_sec_, .used = true};
    return true;
}

bool FeedbackWorld::trigger(BuiltinFeedbackCue cue, u32 device_id, f32 gain) noexcept {
    return trigger(builtin_feedback_cue_id(cue), device_id, gain);
}

bool FeedbackWorld::trigger(StrID cue_id, u32 device_id, f32 gain) noexcept {
    const usize cue_idx = find_cue_index(cue_id);
    if (cue_idx >= cue_count_) {
        return false;
    }
    const FeedbackCueDef& def = cues_[cue_idx].def;
    if (def.duration_sec <= 0.0f) {
        return false;
    }
    if (!check_and_stamp_cooldown(device_id, cue_id, def.cooldown_sec)) {
        return false;
    }
    if (find_or_add_device(device_id) >= kMaxFeedbackDevices) {
        return false;
    }
    const ActiveInstance inst{
        .device_id = device_id,
        .cue_id = cue_id,
        .def = def,
        .gain = clamp_finite(gain, 0.0f, 2.0f),
        .remaining_sec = def.duration_sec,
    };
    if (active_count_ < kMaxActiveFeedbackInstances) {
        active_[active_count_++] = inst;
        recompute_outputs();
        return true;
    }
    usize victim = 0u;
    for (usize i = 1u; i < active_count_; ++i) {
        if (active_[i].def.priority < active_[victim].def.priority ||
            (active_[i].def.priority == active_[victim].def.priority &&
             active_[i].remaining_sec < active_[victim].remaining_sec)) {
            victim = i;
        }
    }
    if (inst.def.priority < active_[victim].def.priority) {
        return false;
    }
    active_[victim] = inst;
    recompute_outputs();
    return true;
}

void FeedbackWorld::update(f32 dt_seconds) noexcept {
    if (!std::isfinite(dt_seconds) || dt_seconds <= 0.0f) {
        return;
    }
    clock_sec_ += static_cast<f64>(dt_seconds);
    usize write_idx = 0u;
    for (usize i = 0u; i < active_count_; ++i) {
        ActiveInstance& inst = active_[i];
        inst.remaining_sec -= dt_seconds;
        if (inst.remaining_sec <= 0.0f) {
            continue;
        }
        if (write_idx != i) {
            active_[write_idx] = inst;
        }
        ++write_idx;
    }
    active_count_ = write_idx;
    recompute_outputs();
}

void FeedbackWorld::recompute_outputs() noexcept {
    for (DeviceSlot& slot : devices_) {
        if (slot.used) {
            slot.output = FeedbackDeviceOutput{.device_id = slot.device_id};
        }
    }
    for (usize i = 0u; i < active_count_; ++i) {
        const ActiveInstance& inst = active_[i];
        for (DeviceSlot& slot : devices_) {
            if (!slot.used || slot.device_id != inst.device_id) {
                continue;
            }
            const f32 scale = master_scale_ * slot.scale * inst.gain;
            if (scale <= 0.0f) {
                break;
            }
            slot.output.low_freq = std::max(slot.output.low_freq, clamp_finite(inst.def.low_freq * scale, 0.0f, 1.0f));
            slot.output.high_freq =
                std::max(slot.output.high_freq, clamp_finite(inst.def.high_freq * scale, 0.0f, 1.0f));
            merge_trigger(slot.output.triggers, inst.def.triggers, scale);
            slot.output.active = slot.output.low_freq > 0.0f || slot.output.high_freq > 0.0f ||
                                 slot.output.triggers.left_resistance > 0.0f ||
                                 slot.output.triggers.right_resistance > 0.0f;
            break;
        }
    }
}

FeedbackDeviceOutput FeedbackWorld::device_output(u32 device_id) const noexcept {
    for (const DeviceSlot& slot : devices_) {
        if (slot.used && slot.device_id == device_id) {
            return slot.output;
        }
    }
    return FeedbackDeviceOutput{.device_id = device_id};
}

void FeedbackWorld::clear_active() noexcept {
    active_count_ = 0u;
    recompute_outputs();
}

} // namespace client
