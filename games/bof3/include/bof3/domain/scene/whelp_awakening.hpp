#pragma once

#include <bof3/domain/scene/whelp_types.hpp>
#include <bof3/types.hpp>

namespace bof3::whelp_scene {

[[nodiscard]] constexpr bool needs_roll(Sequence sequence, u32 phase, u32 frame) noexcept {
    return sequence == Sequence::Awakening && phase >= Tremor && phase <= Burst && frame % 16 == 0;
}

[[nodiscard]] constexpr bool needs_music(Sequence sequence, u32 phase, u32 request) noexcept {
    return sequence == Sequence::Awakening && phase == AwaitMusic && request == 4;
}

constexpr void awaken_step(State& state, const Input& input, Effects& out) noexcept {
    switch (state.phase) {
    case Start:
        out.action = Action::Begin;
        state.remaining = 144;
        state.phase = Descend;
        break;
    case Descend:
    case DescendResumed:
        if (state.remaining) {
            out.height = static_cast<i32>(state.remaining * 8);
            --state.remaining;
        } else {
            out.action = Action::ResetCamera;
            state.phase = AwaitQuake;
        }
        break;
    case AwaitQuake:
        if (input.request == 12) {
            state.remaining = 60;
            state.phase = Tremor;
            state.strength = 0;
        }
        break;
    case Tremor:
        if (tick_remaining(state.remaining)) {
            state.phase = AwaitBurst;
            out.request_delta = 1;
        }
        break;
    case AwaitBurst:
        if (input.request == 17) {
            state.remaining = 60;
            state.phase = Burst;
        }
        break;
    case Burst:
        if (tick_remaining(state.remaining)) {
            out.action = Action::Spawn;
            state.remaining = 132;
            state.phase = AwaitFlash;
            out.request_delta = 1;
        }
        break;
    default:
        break;
    }
}

constexpr void encounter_flash_step(State& state, const Input& input, Effects& out) noexcept {
    switch (state.phase) {
    case AwaitFlash:
        --state.remaining;
        if (state.remaining == 32) {
            out.action = Action::WhiteOut;
            state.phase = Flash;
        }
        break;
    case Flash:
        if (tick_remaining(state.remaining)) {
            out.request_delta = 20 - static_cast<i32>(input.request);
            state.remaining = 64;
            state.phase = Reenter;
        } else if (input.idle) {
            out.action = Action::HideArea;
        }
        break;
    case AwaitStream:
        if (input.request == 20) {
            out.action = Action::Stream;
            state.remaining = 604;
            state.phase = Reenter;
        }
        break;
    case Reenter:
        if (tick_remaining(state.remaining)) {
            out.action = Action::EnterMine;
            state.phase = FadeIn;
        }
        break;
    default:
        break;
    }
}

constexpr void encounter_mine_step(State& state, const Input& input, Effects& out) noexcept {
    switch (state.phase) {
    case FadeIn:
        if (input.idle) {
            out.request_delta = 1 - static_cast<i32>(input.request);
            state.phase = AwaitMusic;
        }
        break;
    case AwaitMusic:
        if (needs_music(state.sequence, state.phase, input.request) && input.ready) {
            out.action = Action::PlayMusic;
            state.phase = AwaitShake;
        }
        break;
    case AwaitShake:
        if (input.request == 5) {
            state.remaining = 32;
            state.phase = Shake;
        }
        break;
    case Shake:
        if (tick_remaining(state.remaining))
            state.phase = AwaitFight;
        else
            out.shake = input.quake;
        break;
    case AwaitFight:
        if (input.request == 7) {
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

constexpr void encounter_step(State& state, const Input& input, Effects& out) noexcept {
    if (state.phase <= Reenter) {
        encounter_flash_step(state, input, out);
        return;
    }
    encounter_mine_step(state, input, out);
}

[[nodiscard]] constexpr Effects advance_awakening(State& state, const Input& input, bool rolled) noexcept {
    Effects out{};
    if (rolled) {
        out.signal = 1u << (input.roll % 3);
        if (out.signal > 1) state.strength = static_cast<u8>(state.strength + 16);
    }
    // The script shakes the focus on the last tick of both waits, even
    // when that tick also changes the phase.
    if ((state.phase == Tremor || state.phase == AwaitBurst) && state.strength != 0) {
        --state.strength;
        out.focus = input.quake * 4;
    }
    if (state.phase <= Burst)
        awaken_step(state, input, out);
    else
        encounter_step(state, input, out);
    return out;
}

} // namespace bof3::whelp_scene
