#pragma once

// Unified native haptics, rumble, and adaptive-trigger feedback world.
// Fixed-capacity storage with per-device intensity scaling and cooldown deduplication.
// Zero steady-state heap allocations in trigger and update paths.

#include <engine/base/strings.hpp>
#include <engine/base/types.hpp>

#include <array>

namespace client {

using namespace core;
using core::StrID;

inline constexpr usize kMaxFeedbackCues = 32u;
inline constexpr usize kMaxFeedbackDevices = 8u;
inline constexpr usize kMaxActiveFeedbackInstances = 32u;

enum class BuiltinFeedbackCue : u8 {
    HitLight = 0,
    HitCrit,
    DragonRoar,
    FishingBite,
    UITick,
    UIConfirm,
    UIError,
};

[[nodiscard]] StrID builtin_feedback_cue_id(BuiltinFeedbackCue cue) noexcept;

struct AdaptiveTriggerState {
    f32 left_resistance = 0.0f;
    f32 left_start = 0.0f;
    f32 right_resistance = 0.0f;
    f32 right_start = 0.0f;
};

struct FeedbackCueDef {
    f32 low_freq = 0.0f;
    f32 high_freq = 0.0f;
    f32 duration_sec = 0.1f;
    f32 cooldown_sec = 0.05f;
    u8 priority = 1u;
    AdaptiveTriggerState triggers{};
};

struct FeedbackDeviceOutput {
    u32 device_id = 0u;
    f32 low_freq = 0.0f;
    f32 high_freq = 0.0f;
    AdaptiveTriggerState triggers{};
    bool active = false;
};

class FeedbackWorld {
public:
    FeedbackWorld() noexcept;

    bool register_cue(StrID id, const FeedbackCueDef& def) noexcept;
    [[nodiscard]] const FeedbackCueDef* find_cue(StrID id) const noexcept;
    [[nodiscard]] usize cue_count() const noexcept { return cue_count_; }

    void set_master_scale(f32 scale) noexcept;
    [[nodiscard]] f32 master_scale() const noexcept { return master_scale_; }
    bool set_device_scale(u32 device_id, f32 scale) noexcept;
    [[nodiscard]] f32 device_scale(u32 device_id) const noexcept;

    bool trigger(BuiltinFeedbackCue cue, u32 device_id = 0u, f32 gain = 1.0f) noexcept;
    bool trigger(StrID cue_id, u32 device_id = 0u, f32 gain = 1.0f) noexcept;

    void update(f32 dt_seconds) noexcept;
    [[nodiscard]] FeedbackDeviceOutput device_output(u32 device_id) const noexcept;
    [[nodiscard]] usize active_count() const noexcept { return active_count_; }
    void clear_active() noexcept;

private:
    struct CueSlot {
        StrID id{};
        FeedbackCueDef def{};
    };

    struct DeviceSlot {
        u32 device_id = 0u;
        f32 scale = 1.0f;
        bool used = false;
        FeedbackDeviceOutput output{};
    };

    struct CooldownSlot {
        u32 device_id = 0u;
        StrID cue_id{};
        f64 last_trigger_sec = -1000.0;
        bool used = false;
    };

    struct ActiveInstance {
        u32 device_id = 0u;
        StrID cue_id{};
        FeedbackCueDef def{};
        f32 gain = 1.0f;
        f32 remaining_sec = 0.0f;
    };

    usize find_cue_index(StrID id) const noexcept;
    usize find_or_add_device(u32 device_id) noexcept;
    bool check_and_stamp_cooldown(u32 device_id, StrID cue_id, f32 cooldown_sec) noexcept;
    void recompute_outputs() noexcept;

    std::array<CueSlot, kMaxFeedbackCues> cues_{};
    usize cue_count_ = 0u;
    std::array<DeviceSlot, kMaxFeedbackDevices> devices_{};
    std::array<CooldownSlot, kMaxActiveFeedbackInstances> cooldowns_{};
    std::array<ActiveInstance, kMaxActiveFeedbackInstances> active_{};
    usize active_count_ = 0u;
    f32 master_scale_ = 1.0f;
    f64 clock_sec_ = 0.0;
};

} // namespace client
