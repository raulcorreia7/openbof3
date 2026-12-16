#include <bof3/compat/input.hpp>
#include <bof3/name_editor.hpp>
#include <bof3/title_choice.hpp>
#include <bof3/title_sequence.hpp>

#include "sys/input.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <iostream>

#ifdef COMPAT_NATIVE_INPUT
  #include "name_editor_oracle.h"
  #include "title_choice_probe.h"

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
bool check_choice(unsigned cards, unsigned mask, unsigned gates, unsigned pressed, unsigned lead) {
    TitleChoice choice;
    const auto a = cards / 4;
    const auto b = cards % 4;
    const auto scan = compat_choice_scan(a, b);
    const auto notice = choice.begin(static_cast<TitleChoice::Card>(a), static_cast<TitleChoice::Card>(b));
    if (scan.notice != static_cast<unsigned>(notice) || scan.has_save != choice.has_save) return false;

    const auto tick = [&](unsigned edges, bool enabled = true, bool idle = true) {
        const auto expected = compat_choice_step(edges, mask, enabled, idle);
        const auto actual = choice.advance({enabled, (edges & 0x5000u) != 0, (edges & (mask | 0x0800u)) != 0, idle});
        const auto scene = 1u + static_cast<unsigned>(actual.destination);
        const auto phase = scene == 1 ? 3u + static_cast<unsigned>(choice.phase) : 0u;
        // Move (cue 1) precedes confirm (cue 5) when both edges arrive together.
        const auto cues = actual.confirmed ? (actual.moved ? 15u : 5u) : (actual.moved ? 1u : 0u);
        return expected.scene == scene && expected.phase == phase && expected.cues == cues &&
               expected.cursor == (choice.has_save ? unsigned(choice.new_game) : 255u) && expected.top == choice.top &&
               expected.bottom == choice.bottom && expected.shade == (choice.slide_ticks * 16u) % 256;
    };
    for (unsigned i = 0; i < 17; ++i) {
        if (!tick(0xffffu)) return false;
    }
    for (unsigned i = 0; i < lead; ++i) {
        if (!tick(i == 0 ? 0x1000u : 0u)) return false;
    }
    if (!tick(pressed, (gates & 1u) != 0, (gates & 2u) != 0)) return false;
    if (choice.phase == TitleChoice::Phase::Pick && !tick(mask)) return false;
    return tick(0xffffu, true, false) && tick(0xffffu);
}

bool check_choices() {
    // All card pairs, two mappings, every direction/Start/Cross/Circle chord and both gates.
    for (unsigned setup = 0; setup < 128; ++setup) {
        const auto mask = (setup & 4u) ? 0x20u : 0x40u;
        for (unsigned keys = 0; keys < 128; ++keys) {
            const unsigned pressed = ((keys & 15u) << 12) | ((keys & 16u) << 7) | (keys & 96u);
            for (unsigned lead = 0; lead <= 8; ++lead) {
                if (check_choice(setup / 8, mask, setup % 4, pressed, lead)) continue;
                std::cerr << "Title choice mismatch at setup " << setup << ", keys " << keys << ", lead " << lead
                          << '\n';
                return false;
            }
        }
    }
    return true;
}

bool check_name_pick(NameEditor& editor, NamePickSample sample, unsigned page, unsigned buttons) {
    auto expected = sample;
    const auto repeated = buttons & (kPadDirectional | kPadL1 | kPadL2 | kPadR1 | kPadR2);
    compat_native_name_pick(&expected, page, repeated);

    constexpr std::size_t length = sizeof(sample.name);
    editor.reset({sample.draft, length});
    editor.row = static_cast<std::size_t>(sample.row);
    editor.column = static_cast<std::size_t>(sample.column);
    editor.slot = sample.slot;
    const auto held = [repeated](unsigned bit) { return (repeated & bit) != 0; };
    const auto edge = [&sample](unsigned bit) { return (sample.pressed & bit) != 0; };
    const auto result = editor.advance({{compat_native_name_grid(page), 8 * 12}, 12, 2}, sample.name,
                                       {.up = held(kPadLup),
                                        .down = held(kPadLdown),
                                        .left = held(kPadLleft),
                                        .right = held(kPadLright),
                                        .choose = edge(kPadRdown),
                                        .next = edge(kPadRright) || held(kPadR1 | kPadR2),
                                        .back = edge(kPadRleft) || held(kPadL1 | kPadL2),
                                        .erase = edge(kPadRup),
                                        .start = edge(kPadStart)});
    constexpr std::array<std::uint8_t, 7> ids{0, 0, 1, 3, 5, 6, 7};
    for (const auto cue : {result.movement, result.selection, result.edit}) {
        if (cue != NameEditor::Cue::None) sample.sounds[sample.count++] = ids[static_cast<unsigned>(cue)];
    }
    sample.row = static_cast<std::int8_t>(editor.row);
    sample.column = static_cast<std::int8_t>(editor.column);
    sample.slot = static_cast<std::uint8_t>(editor.slot);
    std::ranges::copy(editor.draft, sample.draft);
    if (result.changed) sample.draft[length] = 0;
    if (result.quit) {
        sample.step = 0;
        sample.substate = 1;
    }
    if (result.press_start) sample.pressed |= kPadStart;
    if (result.confirmed) {
        std::ranges::copy(editor.draft, sample.name);
        sample.fade = 1;
        ++sample.step;
    }
    return sample == expected;
}

bool check_name_editor() {
    NameEditor editor;
    constexpr std::uint8_t drafts[][6] = {{255, 255, 255, 255, 255, 1},
                                          {'A', 'B', 'C', 'D', 'E', 1},
                                          {255, 'A', 255, 0, 255, 0},
                                          {'A', 255, 'B', 255, 255, 1}};
    // Exercise every button chord on glyphs, both halves of wide commands and the empty cell left of Quit.
    for (unsigned chord = 0; chord < 8192; ++chord) {
        const unsigned buttons = (chord & 0xffu) | ((chord & 0x1f00u) << 3);
        for (const unsigned cell : {0u, 11u, 29u, 35u, 46u, 59u, 69u, 70u, 83u}) {
            NamePickSample sample{};
            std::ranges::copy(drafts[(chord + cell) % 4], sample.draft);
            std::ranges::copy_n("Ryu\0", 5, sample.name);
            sample.row = static_cast<std::int8_t>(cell / 12);
            sample.column = static_cast<std::int8_t>(cell % 12);
            sample.slot = static_cast<std::uint8_t>((chord + cell) % 5);
            sample.step = sample.substate = 2;
            sample.pressed = static_cast<std::uint16_t>(buttons);
            if (!check_name_pick(editor, sample, 2, buttons)) {
                std::cerr << "Name entry cell " << cell << " buttons " << buttons << '\n';
                return false;
            }
        }
    }
    return true;
}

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
    if (!check_name_editor() || !check_choices()) return 1;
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
