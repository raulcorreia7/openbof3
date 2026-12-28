#pragma once

// Unified facial animation state, procedural blinking, dialogue lip-sync, eye look-at
// saccades, 2D portrait UV swap mapping, and 3D glTF morph-target weight solver (ARKit/VRM).

#include <engine/core/math/vector.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <span>

namespace client {

using core::f32;
using core::Str;
using core::StrView;
using core::u32;
using core::u64;
using core::u8;
using core::Vec2;

inline constexpr f32 kDefaultBlinkIntervalMin = 2.5f;
inline constexpr f32 kDefaultBlinkIntervalMax = 5.5f;
inline constexpr f32 kDefaultBlinkDuration = 0.14f;
inline constexpr f32 kDefaultSaccadeIntervalMin = 0.8f;
inline constexpr f32 kDefaultSaccadeIntervalMax = 2.4f;
inline constexpr f32 kDefaultSaccadeAmplitude = 0.18f;
inline constexpr f32 kDefaultLipAttack = 18.0f;
inline constexpr f32 kDefaultLipRelease = 10.0f;
inline constexpr u64 kDefaultFacialSeed = 0x51C0FACEULL;
inline constexpr u32 kDefaultPortraitGridSize = 4u;

enum class FacialMood : u8 {
    Neutral,
    Happy,
    Sad,
    Angry,
    Surprised,
    Determined,
    Blink,
};

enum class Viseme : u8 {
    Silence,
    AA,
    EE,
    II,
    OO,
    UU,
    FV,
    MBP,
};

struct FacialExpressionState {
    FacialMood mood = FacialMood::Neutral;
    f32 blink_weight = 0.0f;
    f32 mouth_open = 0.0f;
    Viseme viseme = Viseme::Silence;
    Vec2 gaze_uv{0.0f, 0.0f};
};

struct PortraitUvRect {
    Vec2 uv_min{0.0f, 0.0f};
    Vec2 uv_max{1.0f, 1.0f};
};

struct PortraitUvMapping {
    u32 cols = kDefaultPortraitGridSize;
    u32 rows = kDefaultPortraitGridSize;
    u32 eye_row_offset = 0u;
    u32 mouth_row_offset = 1u;

    [[nodiscard]] PortraitUvRect ResolveMoodUv(FacialMood mood) const noexcept;
    [[nodiscard]] PortraitUvRect ResolveEyeUv(const FacialExpressionState& state) const noexcept;
    [[nodiscard]] PortraitUvRect ResolveMouthUv(const FacialExpressionState& state) const noexcept;
};

struct FacialConfig {
    f32 blink_interval_min = kDefaultBlinkIntervalMin;
    f32 blink_interval_max = kDefaultBlinkIntervalMax;
    f32 blink_duration = kDefaultBlinkDuration;
    f32 saccade_interval_min = kDefaultSaccadeIntervalMin;
    f32 saccade_interval_max = kDefaultSaccadeIntervalMax;
    f32 saccade_amplitude = kDefaultSaccadeAmplitude;
    f32 lip_sync_attack = kDefaultLipAttack;
    f32 lip_sync_release = kDefaultLipRelease;
    u64 rng_seed = kDefaultFacialSeed;
};

// Maps a unified FacialExpressionState to ARKit and VRM morph-target blendshape weights.
void SolveMorphTargetWeights(const FacialExpressionState& state, std::span<const Str> target_names,
                             std::span<f32> out_weights) noexcept;

class FacialRig {
public:
    FacialRig() noexcept;
    explicit FacialRig(const FacialConfig& config) noexcept;

    void SetConfig(const FacialConfig& config) noexcept;
    void SetMood(FacialMood mood) noexcept { m_state.mood = mood; }
    void SetLookTarget(const Vec2& gaze_uv) noexcept;
    void TriggerBlink() noexcept;

    void FeedDialogueRms(f32 rms_amplitude, Viseme viseme) noexcept;
    void FeedDialogueSyllable(char32_t codepoint, f32 duration_sec) noexcept;

    void Update(f32 dt_sec) noexcept;

    [[nodiscard]] const FacialExpressionState& State() const noexcept { return m_state; }
    [[nodiscard]] static Viseme ClassifySyllable(char32_t codepoint) noexcept;

    [[nodiscard]] PortraitUvRect ResolveEyeUv(const PortraitUvMapping& mapping) const noexcept {
        return mapping.ResolveEyeUv(m_state);
    }
    [[nodiscard]] PortraitUvRect ResolveMouthUv(const PortraitUvMapping& mapping) const noexcept {
        return mapping.ResolveMouthUv(m_state);
    }
    void SolveMorphWeights(std::span<const Str> target_names, std::span<f32> out_weights) const noexcept {
        SolveMorphTargetWeights(m_state, target_names, out_weights);
    }

private:
    void ScheduleNextBlink() noexcept;
    void ScheduleNextSaccade() noexcept;
    void UpdateBlink(f32 dt_sec) noexcept;
    void UpdateSaccade(f32 dt_sec) noexcept;
    void UpdateLipSync(f32 dt_sec) noexcept;

    FacialConfig m_config{};
    FacialExpressionState m_state{};
    core::Xoshiro256PlusPlus m_rng;

    Vec2 m_look_target{0.0f, 0.0f};
    Vec2 m_saccade_offset{0.0f, 0.0f};
    f32 m_saccade_timer = 1.0f;

    f32 m_blink_timer = 2.0f;
    f32 m_blink_elapsed = 0.0f;
    bool m_blinking = false;

    f32 m_target_mouth_open = 0.0f;
    f32 m_syllable_remaining = 0.0f;
    Viseme m_active_viseme = Viseme::Silence;
};

} // namespace client
