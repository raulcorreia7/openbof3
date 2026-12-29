#include <engine/client/render/facial_anim.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace client {

namespace {

constexpr f32 kBlinkOpenThreshold = 0.25f;
constexpr f32 kBlinkClosedThreshold = 0.7f;
constexpr f32 kMouthWideThreshold = 0.6f;
constexpr f32 kMouthHalfThreshold = 0.2f;
constexpr f32 kSyllableOpenPeak = 0.85f;
constexpr f32 kConsonantOpenPeak = 0.35f;
constexpr f32 kClosedConsonantPeak = 0.1f;
constexpr f32 kMinDuration = 1e-4f;
constexpr f32 kSaccadeLerpRate = 12.0f;
constexpr u32 kEyeColClosed = 2u;
constexpr u32 kEyeColHalf = 1u;
constexpr u32 kMouthColWide = 2u;
constexpr u32 kMouthColHalf = 1u;
constexpr f32 kVowelWeightFull = 1.0f;
constexpr f32 kVowelWeightMid = 0.6f;
constexpr f32 kSmileWeight = 1.0f;
constexpr f32 kAngryBrowWeight = 0.9f;
constexpr f32 kSadBrowWeight = 0.8f;
constexpr f32 kSurprisedWeight = 1.0f;
constexpr f32 kDeterminedWeight = 0.6f;
constexpr u32 kGridColThird = 3u;
constexpr u32 kGridColSecond = 2u;

[[nodiscard]] PortraitUvRect MakeCellUv(u32 cols, u32 rows, u32 col, u32 row) noexcept {
    const u32 safe_cols = std::max<u32>(1u, cols);
    const u32 safe_rows = std::max<u32>(1u, rows);
    const f32 u0 = static_cast<f32>(col % safe_cols) / static_cast<f32>(safe_cols);
    const f32 v0 = static_cast<f32>(row % safe_rows) / static_cast<f32>(safe_rows);
    return PortraitUvRect{
        Vec2{u0, v0},
        Vec2{u0 + 1.0f / static_cast<f32>(safe_cols), v0 + 1.0f / static_cast<f32>(safe_rows)},
    };
}

constexpr usize kMaxMorphAliases = 5u;

[[nodiscard]] f32 EvalBlink(const FacialExpressionState& s) noexcept {
    return std::clamp(s.blink_weight, 0.0f, 1.0f);
}
[[nodiscard]] f32 EvalOpen(const FacialExpressionState& s) noexcept {
    return std::clamp(s.mouth_open, 0.0f, 1.0f);
}
template <Viseme V, f32 Scale = 1.0f> [[nodiscard]] f32 EvalViseme(const FacialExpressionState& s) noexcept {
    return s.viseme == V ? EvalOpen(s) * Scale : 0.0f;
}
[[nodiscard]] f32 EvalMouthClose(const FacialExpressionState& s) noexcept {
    return s.viseme == Viseme::MBP ? 1.0f - EvalOpen(s) : 0.0f;
}
template <int Axis, f32 Sign> [[nodiscard]] f32 EvalGaze(const FacialExpressionState& s) noexcept {
    const f32 v = Axis == 0 ? s.gaze_uv.x : s.gaze_uv.y;
    return std::max(0.0f, Sign * std::clamp(v, -1.0f, 1.0f));
}
template <FacialMood M, f32 W = 1.0f> [[nodiscard]] f32 EvalMood(const FacialExpressionState& s) noexcept {
    return s.mood == M ? W : 0.0f;
}
[[nodiscard]] f32 EvalBrowDown(const FacialExpressionState& s) noexcept {
    if (s.mood == FacialMood::Angry) return kAngryBrowWeight;
    return s.mood == FacialMood::Determined ? kDeterminedWeight : 0.0f;
}
[[nodiscard]] f32 EvalBrowUp(const FacialExpressionState& s) noexcept {
    if (s.mood == FacialMood::Surprised) return kSurprisedWeight;
    return s.mood == FacialMood::Sad ? kSadBrowWeight : 0.0f;
}

struct MorphGroup {
    f32 (*eval)(const FacialExpressionState&) noexcept;
    std::array<StrView, kMaxMorphAliases> names;
};

constexpr auto kMorphGroups = std::to_array<MorphGroup>({
    {EvalBlink, {"eyeBlinkLeft", "eyeBlinkRight", "blink", "blinkLeft", "blinkRight"}},
    {EvalOpen, {"jawOpen"}},
    {EvalViseme<Viseme::AA>, {"aa"}},
    {EvalViseme<Viseme::EE>, {"ee"}},
    {EvalViseme<Viseme::II>, {"ih"}},
    {EvalViseme<Viseme::OO, kVowelWeightFull>, {"oh", "mouthFunnel"}},
    {EvalViseme<Viseme::UU, kVowelWeightMid>, {"ou", "mouthPucker"}},
    {EvalMouthClose, {"mouthClose"}},
    {EvalGaze<0, -1.0f>, {"eyeLookOutLeft", "eyeLookInRight", "lookLeft"}},
    {EvalGaze<0, 1.0f>, {"eyeLookInLeft", "eyeLookOutRight", "lookRight"}},
    {EvalGaze<1, 1.0f>, {"eyeLookUpLeft", "eyeLookUpRight", "lookUp"}},
    {EvalGaze<1, -1.0f>, {"eyeLookDownLeft", "eyeLookDownRight", "lookDown"}},
    {EvalMood<FacialMood::Neutral>, {"neutral"}},
    {EvalMood<FacialMood::Happy, kSmileWeight>, {"happy", "mouthSmileLeft", "mouthSmileRight"}},
    {EvalMood<FacialMood::Sad, kSadBrowWeight>, {"sad", "mouthFrownLeft", "mouthFrownRight"}},
    {EvalBrowDown, {"angry", "browDownLeft", "browDownRight"}},
    {EvalBrowUp, {"surprised", "browInnerUp"}},
    {EvalMood<FacialMood::Determined, kDeterminedWeight>, {"determined"}},
});

[[nodiscard]] f32 SolveSingleMorph(const FacialExpressionState& state, StrView name) noexcept {
    for (const auto& group : kMorphGroups) {
        for (const StrView alias : group.names) {
            if (!alias.empty() && alias == name) return group.eval(state);
        }
    }
    return 0.0f;
}

[[nodiscard]] f32 RandomRange(core::Xoshiro256PlusPlus& rng, f32 lo, f32 hi) noexcept {
    if (hi <= lo) return lo;
    return lo + rng.NextF32() * (hi - lo);
}

} // namespace

PortraitUvRect PortraitUvMapping::ResolveMoodUv(FacialMood mood) const noexcept {
    const auto idx = static_cast<u32>(mood);
    return MakeCellUv(cols, rows, idx % std::max<u32>(1u, cols), idx / std::max<u32>(1u, cols));
}

PortraitUvRect PortraitUvMapping::ResolveEyeUv(const FacialExpressionState& state) const noexcept {
    u32 col = 0u;
    if (state.blink_weight >= kBlinkClosedThreshold || state.mood == FacialMood::Blink)
        col = kEyeColClosed;
    else if (state.blink_weight >= kBlinkOpenThreshold)
        col = kEyeColHalf;
    else if (state.mood == FacialMood::Surprised)
        col = kGridColThird;
    return MakeCellUv(cols, rows, col, eye_row_offset);
}

PortraitUvRect PortraitUvMapping::ResolveMouthUv(const FacialExpressionState& state) const noexcept {
    u32 col = 0u;
    if (state.viseme == Viseme::OO || state.viseme == Viseme::UU)
        col = kGridColThird;
    else if (state.mouth_open >= kMouthWideThreshold)
        col = kMouthColWide;
    else if (state.mouth_open >= kMouthHalfThreshold)
        col = kMouthColHalf;
    else if (state.mood == FacialMood::Happy)
        col = kGridColSecond;
    return MakeCellUv(cols, rows, col, mouth_row_offset);
}

void SolveMorphTargetWeights(const FacialExpressionState& state, std::span<const Str> target_names,
                             std::span<f32> out_weights) noexcept {
    const usize n = std::min(target_names.size(), out_weights.size());
    for (usize i = 0u; i < n; ++i) {
        out_weights[i] = SolveSingleMorph(state, target_names[i]);
    }
}

FacialRig::FacialRig() noexcept : m_rng(m_config.rng_seed) {
    ScheduleNextBlink();
    ScheduleNextSaccade();
}

FacialRig::FacialRig(const FacialConfig& config) noexcept : m_config(config), m_rng(config.rng_seed) {
    ScheduleNextBlink();
    ScheduleNextSaccade();
}

void FacialRig::SetConfig(const FacialConfig& config) noexcept {
    m_config = config;
    m_rng = core::Xoshiro256PlusPlus{config.rng_seed};
    ScheduleNextBlink();
    ScheduleNextSaccade();
}

void FacialRig::SetLookTarget(const Vec2& gaze_uv) noexcept {
    m_look_target = Vec2{std::clamp(gaze_uv.x, -1.0f, 1.0f), std::clamp(gaze_uv.y, -1.0f, 1.0f)};
}

void FacialRig::TriggerBlink() noexcept {
    m_blinking = true;
    m_blink_elapsed = 0.0f;
}

void FacialRig::FeedDialogueRms(f32 rms_amplitude, Viseme viseme) noexcept {
    const f32 amp = std::clamp(rms_amplitude, 0.0f, 1.0f);
    m_target_mouth_open = amp;
    m_active_viseme = amp > kMinDuration ? viseme : Viseme::Silence;
    m_syllable_remaining = 0.0f;
}

void FacialRig::FeedDialogueSyllable(char32_t codepoint, f32 duration_sec) noexcept {
    const Viseme v = ClassifySyllable(codepoint);
    m_active_viseme = v;
    m_syllable_remaining = std::max(0.0f, duration_sec);
    if (v == Viseme::Silence) {
        m_target_mouth_open = 0.0f;
    } else if (v == Viseme::MBP) {
        m_target_mouth_open = kClosedConsonantPeak;
    } else if (v == Viseme::FV) {
        m_target_mouth_open = kConsonantOpenPeak;
    } else {
        m_target_mouth_open = kSyllableOpenPeak;
    }
}

Viseme FacialRig::ClassifySyllable(char32_t codepoint) noexcept {
    char32_t c = codepoint;
    if (c >= U'A' && c <= U'Z') c = static_cast<char32_t>(c + (U'a' - U'A'));
    switch (c) {
    case U'a':
        return Viseme::AA;
    case U'e':
        return Viseme::EE;
    case U'i':
    case U'y':
        return Viseme::II;
    case U'o':
        return Viseme::OO;
    case U'u':
    case U'w':
        return Viseme::UU;
    case U'f':
    case U'v':
        return Viseme::FV;
    case U'm':
    case U'b':
    case U'p':
        return Viseme::MBP;
    default:
        return Viseme::Silence;
    }
}

void FacialRig::Update(f32 dt_sec) noexcept {
    if (!std::isfinite(dt_sec) || dt_sec <= 0.0f) return;
    UpdateBlink(dt_sec);
    UpdateSaccade(dt_sec);
    UpdateLipSync(dt_sec);
}

void FacialRig::ScheduleNextBlink() noexcept {
    m_blink_timer = RandomRange(m_rng, m_config.blink_interval_min, m_config.blink_interval_max);
}

void FacialRig::ScheduleNextSaccade() noexcept {
    m_saccade_timer = RandomRange(m_rng, m_config.saccade_interval_min, m_config.saccade_interval_max);
    const f32 amp = std::max(0.0f, m_config.saccade_amplitude);
    m_saccade_offset = Vec2{RandomRange(m_rng, -amp, amp), RandomRange(m_rng, -amp, amp)};
}

void FacialRig::UpdateBlink(f32 dt_sec) noexcept {
    if (!m_blinking) {
        m_blink_timer -= dt_sec;
        m_state.blink_weight = m_state.mood == FacialMood::Blink ? 1.0f : 0.0f;
        if (m_blink_timer <= 0.0f) {
            TriggerBlink();
        }
        return;
    }
    const f32 dur = std::max(kMinDuration, m_config.blink_duration);
    m_blink_elapsed += dt_sec;
    const f32 t = std::clamp(m_blink_elapsed / dur, 0.0f, 1.0f);
    // Symmetric triangle pulse: 0 -> 1 -> 0 over blink_duration.
    m_state.blink_weight = t < 0.5f ? (t * 2.0f) : ((1.0f - t) * 2.0f);
    if (m_blink_elapsed >= dur) {
        m_blinking = false;
        m_state.blink_weight = 0.0f;
        ScheduleNextBlink();
    }
}

void FacialRig::UpdateSaccade(f32 dt_sec) noexcept {
    m_saccade_timer -= dt_sec;
    if (m_saccade_timer <= 0.0f) {
        ScheduleNextSaccade();
    }
    const Vec2 goal{
        std::clamp(m_look_target.x + m_saccade_offset.x, -1.0f, 1.0f),
        std::clamp(m_look_target.y + m_saccade_offset.y, -1.0f, 1.0f),
    };
    const f32 alpha = std::clamp(dt_sec * kSaccadeLerpRate, 0.0f, 1.0f);
    m_state.gaze_uv = math::Lerp(m_state.gaze_uv, goal, alpha);
}

void FacialRig::UpdateLipSync(f32 dt_sec) noexcept {
    if (m_syllable_remaining > 0.0f) {
        m_syllable_remaining -= dt_sec;
        if (m_syllable_remaining <= 0.0f) {
            m_syllable_remaining = 0.0f;
            m_target_mouth_open = 0.0f;
            m_active_viseme = Viseme::Silence;
        }
    }
    const f32 rate = m_target_mouth_open > m_state.mouth_open ? m_config.lip_sync_attack : m_config.lip_sync_release;
    const f32 alpha = std::clamp(dt_sec * rate, 0.0f, 1.0f);
    m_state.mouth_open = math::Lerp(m_state.mouth_open, m_target_mouth_open, alpha);
    m_state.viseme = m_state.mouth_open > kMinDuration ? m_active_viseme : Viseme::Silence;
}

} // namespace client
