#pragma once

#include <bof3/domain/scene/whelp_types.hpp>
#include <bof3/types.hpp>

namespace bof3::whelp_scene {

namespace detail::awakening {
inline constexpr u32 kRollIntervalFrames = 16u;
inline constexpr u32 kRollSignalSides = 3u;
inline constexpr u8 kTremorStrengthStep = 16u;
inline constexpr i32 kFocusQuakeScale = 4;
inline constexpr u32 kMusicRequest = 4u;
inline constexpr u32 kDescendTicks = 144u;
inline constexpr u32 kDescendHeightScale = 8u;
inline constexpr u32 kQuakeRequest = 12u;
inline constexpr u32 kTremorTicks = 60u;
inline constexpr u32 kBurstRequest = 17u;
inline constexpr u32 kBurstTicks = 60u;
inline constexpr u32 kAwaitFlashTicks = 132u;
inline constexpr u32 kWhiteOutThresholdTicks = 32u;
inline constexpr i32 kReenterRequestTarget = 20;
inline constexpr u32 kReenterTicks = 64u;
inline constexpr u32 kStreamTicks = 604u;
inline constexpr u32 kShakeRequest = 5u;
inline constexpr u32 kShakeTicks = 32u;
inline constexpr u32 kFightRequest = 7u;
} // namespace detail::awakening

[[nodiscard]] constexpr bool NeedsRoll(Sequence sequence, u32 phase, u32 frame) noexcept {
    return sequence == Sequence::Awakening && phase >= Tremor && phase <= Burst &&
           frame % detail::awakening::kRollIntervalFrames == 0;
}

[[nodiscard]] constexpr bool NeedsMusic(Sequence sequence, u32 phase, u32 request) noexcept {
    return sequence == Sequence::Awakening && phase == AwaitMusic && request == detail::awakening::kMusicRequest;
}

constexpr void AwakenStep(State& state, const Input& input, Effects& out) noexcept {
    switch (state.phase) {
    case Start:
        out.action = Action::Begin;
        state.remaining = detail::awakening::kDescendTicks;
        state.phase = Descend;
        break;
    case Descend:
    case DescendResumed:
        if (state.remaining) {
            out.height = static_cast<i32>(state.remaining * detail::awakening::kDescendHeightScale);
            --state.remaining;
        } else {
            out.action = Action::ResetCamera;
            state.phase = AwaitQuake;
        }
        break;
    case AwaitQuake:
        if (input.request == detail::awakening::kQuakeRequest) {
            state.remaining = detail::awakening::kTremorTicks;
            state.phase = Tremor;
            state.strength = 0;
        }
        break;
    case Tremor:
        if (TickRemaining(state.remaining)) {
            state.phase = AwaitBurst;
            out.request_delta = 1;
        }
        break;
    case AwaitBurst:
        if (input.request == detail::awakening::kBurstRequest) {
            state.remaining = detail::awakening::kBurstTicks;
            state.phase = Burst;
        }
        break;
    case Burst:
        if (TickRemaining(state.remaining)) {
            out.action = Action::Spawn;
            state.remaining = detail::awakening::kAwaitFlashTicks;
            state.phase = AwaitFlash;
            out.request_delta = 1;
        }
        break;
    default:
        break;
    }
}

constexpr void EncounterFlashStep(State& state, const Input& input, Effects& out) noexcept {
    switch (state.phase) {
    case AwaitFlash:
        --state.remaining;
        if (state.remaining == detail::awakening::kWhiteOutThresholdTicks) {
            out.action = Action::WhiteOut;
            state.phase = Flash;
        }
        break;
    case Flash:
        if (TickRemaining(state.remaining)) {
            out.request_delta = detail::awakening::kReenterRequestTarget - static_cast<i32>(input.request);
            state.remaining = detail::awakening::kReenterTicks;
            state.phase = Reenter;
        } else if (input.idle) {
            out.action = Action::HideArea;
        }
        break;
    case AwaitStream:
        if (input.request == static_cast<u32>(detail::awakening::kReenterRequestTarget)) {
            out.action = Action::Stream;
            state.remaining = detail::awakening::kStreamTicks;
            state.phase = Reenter;
        }
        break;
    case Reenter:
        if (TickRemaining(state.remaining)) {
            out.action = Action::EnterMine;
            state.phase = FadeIn;
        }
        break;
    default:
        break;
    }
}

constexpr void EncounterMineStep(State& state, const Input& input, Effects& out) noexcept {
    switch (state.phase) {
    case FadeIn:
        if (input.idle) {
            out.request_delta = 1 - static_cast<i32>(input.request);
            state.phase = AwaitMusic;
        }
        break;
    case AwaitMusic:
        if (NeedsMusic(state.sequence, state.phase, input.request) && input.ready) {
            out.action = Action::PlayMusic;
            state.phase = AwaitShake;
        }
        break;
    case AwaitShake:
        if (input.request == detail::awakening::kShakeRequest) {
            state.remaining = detail::awakening::kShakeTicks;
            state.phase = Shake;
        }
        break;
    case Shake:
        if (TickRemaining(state.remaining))
            state.phase = AwaitFight;
        else
            out.shake = input.quake;
        break;
    case AwaitFight:
        if (input.request == detail::awakening::kFightRequest) {
            out.action = Action::GaryAndMogu;
            state.phase = InBattle;
        }
        break;
    case Victory:
        out.action = Action::FreeParty;
        out.request_delta = 1;
        state.phase = Start;
        break;
    default:
        break;
    }
}

constexpr void EncounterStep(State& state, const Input& input, Effects& out) noexcept {
    if (state.phase <= Reenter) {
        EncounterFlashStep(state, input, out);
        return;
    }
    EncounterMineStep(state, input, out);
}

[[nodiscard]] constexpr Effects AdvanceAwakening(State& state, const Input& input, bool rolled) noexcept {
    Effects out{};
    if (rolled) {
        out.signal = 1u << (input.roll % detail::awakening::kRollSignalSides);
        if (out.signal > 1) state.strength = static_cast<u8>(state.strength + detail::awakening::kTremorStrengthStep);
    }
    // The script shakes the focus on the last tick of both waits, even
    // when that tick also changes the phase.
    if ((state.phase == Tremor || state.phase == AwaitBurst) && state.strength != 0) {
        --state.strength;
        out.focus = input.quake * detail::awakening::kFocusQuakeScale;
    }
    if (state.phase <= Burst)
        AwakenStep(state, input, out);
    else
        EncounterStep(state, input, out);
    return out;
}

} // namespace bof3::whelp_scene
