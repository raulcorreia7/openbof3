#pragma once

#include <cstdint>

namespace bof3 {

// Title time advances on frontend dispatches, including a dispatch that consumes Start.
struct TitleSequence {
    enum class Phase : std::uint8_t { Load, Mural, Banner, Prompt, Attract, Watch, Return, Leave };
    enum class Action : std::uint8_t {
        Wait,
        Load,
        OpenPrompt,
        FadeToAttract,
        StartAttract,
        DrawChoice,
        EndAttract,
        ClearChoice,
        Select,
        Leave
    };

    struct Input {
        bool enabled;
        bool start;
        bool ready;
        bool window_idle;
        bool main_idle;
        bool prompt_open;
        bool mural_complete;
        bool action;
    };

    struct Timing {
        std::uint32_t banner{360};
        std::uint32_t prompt{900};
    };

    Phase phase = Phase::Load;
    std::uint32_t remaining = 0;
    Timing timing{};

    void reset() noexcept {
        phase = Phase::Load;
        remaining = 0;
    }

    [[nodiscard]] Action advance(const Input& input) noexcept {
        if (input.enabled && input.start && input.ready && input.window_idle && input.main_idle) {
            if (phase < Phase::Prompt) {
                phase = Phase::Banner;
                remaining = 1;
            } else if (input.prompt_open) {
                phase = Phase::Leave;
                return Action::Select;
            }
        }
        switch (phase) {
        case Phase::Load:
            phase = Phase::Mural;
            return Action::Load;
        case Phase::Mural:
            if (input.mural_complete) {
                phase = Phase::Banner;
                remaining = timing.banner;
            }
            break;
        case Phase::Banner:
            if (--remaining == 0) {
                phase = Phase::Prompt;
                remaining = timing.prompt;
                return Action::OpenPrompt;
            }
            break;
        case Phase::Prompt:
            if (--remaining == 0) {
                phase = Phase::Attract;
                return Action::FadeToAttract;
            }
            break;
        case Phase::Attract:
            if (input.window_idle) {
                phase = Phase::Watch;
                return Action::StartAttract;
            }
            break;
        case Phase::Watch:
            if (input.main_idle) {
                phase = Phase::Load;
            } else if (input.ready && input.window_idle && input.action) {
                phase = Phase::Return;
                return Action::EndAttract;
            } else {
                return Action::DrawChoice;
            }
            break;
        case Phase::Return:
            if (input.main_idle) {
                phase = Phase::Load;
                return Action::ClearChoice;
            }
            return Action::DrawChoice;
        case Phase::Leave:
            if (input.window_idle) return Action::Leave;
            break;
        }
        return Action::Wait;
    }
};

} // namespace bof3
