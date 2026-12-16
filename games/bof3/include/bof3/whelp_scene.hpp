#pragma once

#include <cstdint>

namespace bof3 {

// One dispatch of Dauna Mine's awakening or escape script. Timers count scenario
// dispatches, including those in which field movement is suspended.
struct WhelpScene {
    enum class Sequence { Awakening, Escape };
    // Scenario entry points are also save and battle continuation identifiers.
    enum Awakening : unsigned {
        Start,
        Descend,
        DescendResumed,
        AwaitQuake,
        Tremor,
        AwaitBurst,
        Burst,
        AwaitFlash,
        Flash,
        AwaitStream,
        Reenter,
        FadeIn,
        AwaitMusic,
        AwaitShake,
        Shake,
        AwaitFight,
        InBattle,
        Victory
    };
    enum class Action {
        Wait,
        Begin,
        ResetCamera,
        Spawn,
        WhiteOut,
        HideArea,
        Stream,
        EnterMine,
        PlayMusic,
        GaryAndMogu,
        FreeParty,
        MeetEngineer,
        MeetForeman,
        MeetMiners,
        FightEngineer,
        FightForeman,
        FightMiners,
        Resume,
        Leave
    };

    struct Input {
        unsigned request{};
        unsigned room_step{};
        bool blocked{}, idle{}, ready{};
        int quake{};
        unsigned roll{};
    };

    struct Effects {
        Action action{};
        unsigned signal{};
        int height{}, focus{}, shake{};
        int request_delta{};
    };

    Sequence sequence{};
    unsigned phase{}, remaining{};
    // This is the script's shared byte, which can also be changed by area programs.
    std::uint8_t strength{};

    [[nodiscard]] bool needs_roll(unsigned frame) const noexcept {
        return sequence == Sequence::Awakening && phase >= Tremor && phase <= Burst && frame % 16 == 0;
    }

    [[nodiscard]] bool needs_music(unsigned request) const noexcept {
        return sequence == Sequence::Awakening && phase == AwaitMusic && request == 4;
    }

    [[nodiscard]] Effects advance(const Input& input, bool rolled) noexcept {
        if (sequence == Sequence::Escape) return escape(input);
        Effects out{};
        if (rolled) {
            out.signal = 1u << (input.roll % 3);
            if (out.signal > 1) strength = static_cast<std::uint8_t>(strength + 16);
        }
        // The script shakes the focus on the last tick of both waits, even
        // when that tick also changes the phase.
        if ((phase == Tremor || phase == AwaitBurst) && strength != 0) {
            --strength;
            out.focus = input.quake * 4;
        }
        if (phase <= Burst)
            awaken(input, out);
        else
            encounter(input, out);
        return out;
    }

private:
    bool elapsed() noexcept {
        if (!remaining) return true;
        --remaining;
        return false;
    }

    void awaken(const Input& input, Effects& out) noexcept {
        switch (phase) {
        case Start:
            out.action = Action::Begin;
            remaining = 144;
            phase = Descend;
            break;
        case Descend:
        case DescendResumed:
            if (remaining) {
                out.height = static_cast<int>(remaining * 8);
                --remaining;
            } else {
                out.action = Action::ResetCamera;
                phase = AwaitQuake;
            }
            break;
        case AwaitQuake:
            if (input.request == 12) {
                remaining = 60;
                phase = Tremor;
                strength = 0;
            }
            break;
        case Tremor:
            if (elapsed()) {
                phase = AwaitBurst;
                out.request_delta = 1;
            }
            break;
        case AwaitBurst:
            if (input.request == 17) {
                remaining = 60;
                phase = Burst;
            }
            break;
        case Burst:
            if (elapsed()) {
                out.action = Action::Spawn;
                remaining = 132;
                phase = AwaitFlash;
                out.request_delta = 1;
            }
            break;
        }
    }

    void encounter(const Input& input, Effects& out) noexcept {
        switch (phase) {
        case AwaitFlash:
            --remaining;
            if (remaining == 32) {
                out.action = Action::WhiteOut;
                phase = Flash;
            }
            break;
        case Flash:
            if (elapsed()) {
                out.request_delta = 20 - static_cast<int>(input.request);
                remaining = 64;
                phase = Reenter;
            } else if (input.idle) {
                out.action = Action::HideArea;
            }
            break;
        case AwaitStream:
            if (input.request == 20) {
                out.action = Action::Stream;
                remaining = 604;
                phase = Reenter;
            }
            break;
        case Reenter:
            if (elapsed()) {
                out.action = Action::EnterMine;
                phase = FadeIn;
            }
            break;
        case FadeIn:
            if (input.idle) {
                out.request_delta = 1 - static_cast<int>(input.request);
                phase = AwaitMusic;
            }
            break;
        case AwaitMusic:
            if (needs_music(input.request) && input.ready) {
                out.action = Action::PlayMusic;
                phase = AwaitShake;
            }
            break;
        case AwaitShake:
            if (input.request == 5) {
                remaining = 32;
                phase = Shake;
            }
            break;
        case Shake:
            if (elapsed())
                phase = AwaitFight;
            else
                out.shake = input.quake;
            break;
        case AwaitFight:
            if (input.request == 7) {
                out.action = Action::GaryAndMogu;
                phase = InBattle;
            }
            break;
        case Victory:
            out.action = Action::FreeParty;
            out.request_delta = 1;
            phase = Start;
            break;
        }
    }

    Effects escape(const Input& input) noexcept {
        if (phase == 0) {
            phase = input.room_step;
        } else if (phase == 50) {
            phase = 0;
            return {Action::Leave};
        } else if (phase == 13 || phase == 23 || phase == 33) {
            phase = 0;
            return {.action = Action::Resume, .request_delta = 1};
        } else {
            struct Room {
                unsigned start, request;
                Action meet, battle;
            };
            constexpr Room rooms[]{{10, 11, Action::MeetEngineer, Action::FightEngineer},
                                   {20, 5, Action::MeetForeman, Action::FightForeman},
                                   {30, 4, Action::MeetMiners, Action::FightMiners}};
            for (const auto& room : rooms) {
                if (phase == room.start && (room.start == 10 || !input.blocked)) {
                    ++phase;
                    return {room.meet};
                }
                if (phase == room.start + 1 && input.request == room.request) {
                    ++phase;
                    return {room.battle};
                }
            }
        }
        return {};
    }
};

} // namespace bof3
