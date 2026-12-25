#pragma once

// Unified native haptics, rumble, and adaptive-trigger feedback world.
// Fixed-capacity storage with per-device intensity scaling and cooldown deduplication.
// Zero steady-state heap allocations in trigger and update paths.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <array>

namespace client {

using core::f32;
using core::f64;
using core::StrID;
using core::u32;
using core::u8;
using core::usize;

inline constexpr usize kMaxFeedbackCues = 32u;
inline constexpr usize kMaxFeedbackDevices = 8u;
inline constexpr usize kMaxActiveFeedbackInstances = 32u;
inline constexpr f32 kDefaultFeedbackDurationSec = 0.1f;
inline constexpr f32 kDefaultFeedbackCooldownSec = 0.05f;
inline constexpr f32 kMaxFeedbackDurationSec = 10.0f;
inline constexpr f32 kMaxFeedbackCooldownSec = 10.0f;
inline constexpr f64 kFeedbackUnsetTriggerSec = -1000.0;

enum class BuiltinFeedbackCue : u8 {
    HitLight = 0,
    HitCrit,
    DragonRoar,
    FishingBite,
    UITick,
    UIConfirm,
    UIError,
};

[[nodiscard]] StrID BuiltinFeedbackCueId(BuiltinFeedbackCue cue) noexcept;

struct AdaptiveTriggerState {
    f32 left_resistance = 0.0f;
    f32 left_start = 0.0f;
    f32 right_resistance = 0.0f;
    f32 right_start = 0.0f;
};

struct FeedbackCueDef {
    f32 low_freq = 0.0f;
    f32 high_freq = 0.0f;
    f32 duration_sec = kDefaultFeedbackDurationSec;
    f32 cooldown_sec = kDefaultFeedbackCooldownSec;
    u8 priority = 1u;
    AdaptiveTriggerState triggers{};
    // Optional ADSR envelope parameters. All-zero keeps legacy flat amplitude over duration_sec.
    f32 attack_sec = 0.0f;
    f32 sustain_sec = 0.0f;
    f32 decay_sec = 0.0f;
    f32 sustain_level = 1.0f;
};

// Evaluates the normalized [0, 1] ADSR haptic envelope at `elapsed_sec`.
[[nodiscard]] f32 EvalAdsrEnvelope(const FeedbackCueDef& def, f32 elapsed_sec) noexcept;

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

    bool RegisterCue(StrID id, const FeedbackCueDef& def) noexcept;
    [[nodiscard]] const FeedbackCueDef* FindCue(StrID id) const noexcept {
        const usize idx = FindCueIndex(id);
        return idx < m_cue_count ? &m_cues[idx].def : nullptr;
    }
    [[nodiscard]] usize CueCount() const noexcept { return m_cue_count; }

    void SetMasterScale(f32 scale) noexcept;
    [[nodiscard]] f32 MasterScale() const noexcept { return m_master_scale; }
    bool SetDeviceScale(u32 device_id, f32 scale) noexcept;
    [[nodiscard]] f32 DeviceScale(u32 device_id) const noexcept {
        for (const DeviceSlot& slot : m_devices) {
            if (slot.used && slot.device_id == device_id) return slot.scale;
        }
        return 1.0f;
    }

    bool Trigger(BuiltinFeedbackCue cue, u32 device_id = 0u, f32 gain = 1.0f) noexcept;
    bool Trigger(StrID cue_id, u32 device_id = 0u, f32 gain = 1.0f) noexcept;

    void Update(f32 dt_seconds) noexcept;
    [[nodiscard]] FeedbackDeviceOutput DeviceOutput(u32 device_id) const noexcept {
        for (const DeviceSlot& slot : m_devices) {
            if (slot.used && slot.device_id == device_id) return slot.output;
        }
        return FeedbackDeviceOutput{.device_id = device_id};
    }
    [[nodiscard]] usize ActiveCount() const noexcept { return m_active_count; }
    void ClearActive() noexcept;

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
        f64 last_trigger_sec = kFeedbackUnsetTriggerSec;
        bool used = false;
    };

    struct ActiveInstance {
        u32 device_id = 0u;
        StrID cue_id{};
        FeedbackCueDef def{};
        f32 gain = 1.0f;
        f32 remaining_sec = 0.0f;
        f32 elapsed_sec = 0.0f;
    };

    usize FindCueIndex(StrID id) const noexcept;
    usize FindOrAddDevice(u32 device_id) noexcept;
    bool CheckAndStampCooldown(u32 device_id, StrID cue_id, f32 cooldown_sec) noexcept;
    void RecomputeOutputs() noexcept;

    std::array<CueSlot, kMaxFeedbackCues> m_cues{};
    usize m_cue_count = 0u;
    std::array<DeviceSlot, kMaxFeedbackDevices> m_devices{};
    std::array<CooldownSlot, kMaxActiveFeedbackInstances> m_cooldowns{};
    std::array<ActiveInstance, kMaxActiveFeedbackInstances> m_active{};
    usize m_active_count = 0u;
    f32 m_master_scale = 1.0f;
    f64 m_clock_sec = 0.0;
};

} // namespace client
