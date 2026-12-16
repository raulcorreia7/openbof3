#include <bof3/compat/input.hpp>
#include <bof3/title_sequence.hpp>

#include "sys/input.hpp"

#include <array>
#include <cstdint>
#include <iostream>

#ifdef COMPAT_NATIVE_INPUT
extern "C" {
unsigned compat_native_title_step(unsigned* phase, unsigned* ticks, unsigned input);
void compat_native_input_reset(std::uint16_t delay, std::uint16_t repeat_buttons);
std::uint16_t compat_native_input_repeat_step(std::uint16_t held, std::uint16_t pressed_masked,
                                              std::uint16_t* out_delay, std::uint16_t* out_repeat_buttons);
}
#endif

namespace bof3::compat {
namespace {

struct InputFrame {
    std::uint16_t held;
    std::uint16_t mask;
};

#ifdef COMPAT_NATIVE_INPUT
bool check_title(unsigned phase, unsigned ticks, unsigned input) {
    const auto set = [input](unsigned mask) { return (input & mask) != 0; };
    TitleSequence title{static_cast<TitleSequence::Phase>(phase), ticks};
    // Both Start and Cross interrupt the attract sequence. Only Start can select the title prompt.
    const auto action = title.advance({.enabled = set(1),
                                       .start = set(2),
                                       .ready = set(4),
                                       .window_idle = set(8),
                                       .main_idle = set(16),
                                       .prompt_open = set(32) && !set(64 | 256),
                                       .mural_complete = set(64) && !set(256),
                                       .action = set(2) || set(128)});
    unsigned next = phase;
    unsigned remaining = ticks;
    const auto effect = compat_native_title_step(&next, &remaining, input);
    if (static_cast<unsigned>(title.phase) == next && title.remaining == remaining &&
        static_cast<unsigned>(action) == effect)
        return true;
    std::cerr << "Title phase/timer/input " << phase << '/' << ticks << '/' << input << " expected phase/timer/effect "
              << next << '/' << remaining << '/' << effect << " got " << static_cast<unsigned>(title.phase) << '/'
              << title.remaining << '/' << static_cast<unsigned>(action) << '\n';
    return false;
}
#endif

} // namespace

int run_input_tests() {
    using namespace bof3::compat;

#ifdef COMPAT_NATIVE_INPUT
    for (unsigned phase = 0; phase <= static_cast<unsigned>(TitleSequence::Phase::Leave); ++phase) {
        for (const auto ticks : {1u, 2u, 360u, 900u}) {
            for (unsigned input = 0; input < 512; ++input) {
                if (!check_title(phase, ticks, input)) return 1;
            }
        }
    }
#endif

    // 1. Edge press -> 11 silent hold frames -> frame 12 first repeat -> 3-frame repeat cadence -> release.
    {
        InputRepeatOracle oracle{};
#ifdef COMPAT_NATIVE_INPUT
        compat_native_input_reset(0u, 0u);
#endif
        std::uint16_t prev_held = 0u;
        const auto check_tick = [&](std::uint16_t held, std::uint16_t filter_mask, std::uint16_t expected_out,
                                    int tick_id) -> bool {
            const auto pressed = static_cast<std::uint16_t>(held & static_cast<std::uint16_t>(~prev_held));
            prev_held = held;
            const auto masked = static_cast<std::uint16_t>(pressed & filter_mask);
            const std::uint16_t got = oracle.step(held, masked);
            if (got != expected_out) {
                std::cerr << "InputRepeatOracle mismatch at tick " << tick_id << ": got=" << got
                          << " expected=" << expected_out << '\n';
                return false;
            }
#ifdef COMPAT_NATIVE_INPUT
            std::uint16_t native_delay = 0u;
            std::uint16_t native_buttons = 0u;
            const std::uint16_t native_got =
                compat_native_input_repeat_step(held, masked, &native_delay, &native_buttons);
            if (native_got != got || native_delay != oracle.repeat_delay || native_buttons != oracle.repeat_buttons) {
                std::cerr << "INPUT_GetRepeatedButtons native mismatch at tick " << tick_id << ": native=" << native_got
                          << " oracle=" << got << " delay=(" << native_delay << "," << oracle.repeat_delay
                          << ") buttons=(" << native_buttons << "," << oracle.repeat_buttons << ")\n";
                return false;
            }
#endif
            return true;
        };

        // Hold Down for 25 frames: fires on frames 0, 12, 15, 18, 21, 24.
        for (int t = 0; t < 25; ++t) {
            const bool should_fire = (t == 0) || (t >= 12 && ((t - 12) % 3) == 0);
            if (!check_tick(kPadLdown, kPadDirectional, should_fire ? kPadLdown : 0u, t)) return 1;
        }
        // Release for 3 frames: zero output.
        for (int t = 25; t < 28; ++t) {
            if (!check_tick(0u, kPadDirectional, 0u, t)) return 1;
        }
        // Fresh press of Right: fires immediately, silent for 11 frames, repeats at +12.
        for (int t = 0; t < 16; ++t) {
            const bool should_fire = (t == 0) || (t == 12) || (t == 15);
            if (!check_tick(kPadLright, kPadDirectional, should_fire ? kPadLright : 0u, 100 + t)) return 1;
        }
        // Press non-repeatable face button while holding nothing: filtered out -> 0.
        if (!check_tick(0u, kPadDirectional, 0u, 200)) return 1;
        if (!check_tick(kPadRdown, kPadDirectional, 0u, 201)) return 1;
        if (!check_tick(kPadRdown, kPadDirectional, 0u, 202)) return 1;

        // Chord press (Left + L1) with directional+shoulder filter: repeats both until disjoint release.
        for (int t = 0; t < 15; ++t) {
            const auto chord = static_cast<std::uint16_t>(kPadLleft | kPadL1);
            const auto mask = static_cast<std::uint16_t>(kPadDirectional | kPadL1);
            const bool should_fire = (t == 0) || (t == 12);
            if (!check_tick(chord, mask, should_fire ? chord : 0u, 300 + t)) return 1;
        }
        // Drop L1 while still holding Left: repeat_buttons still overlaps held, so next repeat at +15 fires Left only!
        if (!check_tick(kPadLleft, static_cast<std::uint16_t>(kPadDirectional | kPadL1), kPadLleft, 315)) return 1;
        // Mid-hold press of Up resets delay to 12 and immediately returns held chord (Left|Up).
        const auto chord2 = static_cast<std::uint16_t>(kPadLleft | kPadLup);
        if (!check_tick(chord2, kPadDirectional, chord2, 316)) return 1;
        for (int t = 1; t < 12; ++t) {
            if (!check_tick(chord2, kPadDirectional, 0u, 316 + t)) return 1;
        }
        if (!check_tick(chord2, kPadDirectional, chord2, 328)) return 1;
    }

    // 2. Deterministic pseudo-random fuzzing across 2048 frames comparing C++ oracle vs verbatim C.
    {
        InputRepeatOracle oracle{};
#ifdef COMPAT_NATIVE_INPUT
        compat_native_input_reset(0u, 0u);
#endif
        constexpr std::array<InputFrame, 8> patterns{{
            {0u, kPadDirectional},
            {kPadLup, kPadDirectional},
            {kPadLdown, kPadDirectional},
            {kPadLleft, kPadDirectional},
            {kPadLright, kPadDirectional},
            {static_cast<std::uint16_t>(kPadLup | kPadLright), kPadDirectional},
            {static_cast<std::uint16_t>(kPadLdown | kPadR1), static_cast<std::uint16_t>(kPadDirectional | kPadR1)},
            {kPadStart, kPadDirectional},
        }};
        std::uint32_t rng = 0x9E3779B9u;
        InputRepeat world{};
        const auto controls = world.controls();
        std::uint16_t prev = 0u;
        for (int step = 0; step < 2048; ++step) {
            rng = rng * 1664525u + 1013904223u;
            // Hold same pattern most frames to exercise long holds and repeat boundaries.
            const auto& pat =
                ((rng & 7u) == 0u) ? patterns[(rng >> 8u) % patterns.size()] : patterns[(rng >> 16u) & 3u];
            const std::uint16_t held = ((step % 19) < 16) ? pat.held : 0u;
            const auto pressed = static_cast<std::uint16_t>(held & static_cast<std::uint16_t>(~prev));
            prev = held;
            const auto masked = static_cast<std::uint16_t>(pressed & pat.mask);
            // Battle clears the held mask. Save prompts clear the timer as well.
            if (step % 41 == 0) {
                const bool clear_delay = step % 82 == 0;
                controls.reset(controls.world, clear_delay);
                oracle.repeat_buttons = 0;
                if (clear_delay) oracle.repeat_delay = 0;
#ifdef COMPAT_NATIVE_INPUT
                compat_native_input_reset(oracle.repeat_delay, oracle.repeat_buttons);
#endif
            }
            const std::uint16_t got = oracle.step(held, masked);
            if (controls.repeat(controls.world, held, masked) != got || world.repeat_delay != oracle.repeat_delay ||
                world.repeat_buttons != oracle.repeat_buttons) {
                std::cerr << "World repeat mismatch at step " << step << '\n';
                return 1;
            }
#ifdef COMPAT_NATIVE_INPUT
            std::uint16_t nd = 0u;
            std::uint16_t nb = 0u;
            const std::uint16_t ng = compat_native_input_repeat_step(held, masked, &nd, &nb);
            if (ng != got || nd != oracle.repeat_delay || nb != oracle.repeat_buttons) {
                std::cerr << "INPUT_GetRepeatedButtons fuzz mismatch at step " << step << '\n';
                return 1;
            }
#endif
        }
    }

    return 0;
}

} // namespace bof3::compat
