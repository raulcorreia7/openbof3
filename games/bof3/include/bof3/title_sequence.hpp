#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

namespace bof3 {

struct TitleFades {
    enum class Phase : std::uint8_t { Hidden, Rising, Full, Falling };
    Phase mural{}, prompt{};
    unsigned scroll{}, alpha{}, primary{}, secondary{}, pulse{};

    void begin() noexcept { *this = {.mural = Phase::Rising, .scroll = 200}; }

    void open_prompt() noexcept {
        mural = Phase::Falling;
        prompt = Phase::Rising;
    }

    [[nodiscard]] bool prompt_open() const noexcept { return mural == Phase::Hidden && prompt == Phase::Full; }

    [[nodiscard]] int marker_brightness() const noexcept {
        if (!prompt_open()) return -1;
        return static_cast<int>(std::min(pulse, 64u - pulse) * 4);
    }

    // Each visible tile advances the shared fade, including tiles in a wider viewport.
    [[nodiscard]] std::array<unsigned, 4> advance(int left) noexcept {
        std::array<unsigned, 4> tiles{};
        if (mural != Phase::Hidden) {
            scroll += 2;
            bool visible = false;
            for (unsigned i = 0; i < tiles.size(); ++i) {
                const int right = 320 - static_cast<int>(scroll) + 255 * static_cast<int>(i) + 256;
                if (i < scroll / 640 && right <= left) continue;
                visible = true;
                advance_tile();
                if (mural != Phase::Hidden) tiles[i] = alpha;
            }
            // Custom durations can scroll the entire mural away before Start.
            if (!visible && mural == Phase::Falling) {
                alpha = 0;
                mural = Phase::Hidden;
            }
        }
        if (prompt == Phase::Rising) {
            primary = std::min(primary + 4, 128u);
            secondary = std::min(secondary + 2, 128u);
            if (primary == 128 && secondary == 128) prompt = Phase::Full;
        }
        pulse = prompt_open() ? (pulse + 1) % 64 : 0;
        return tiles;
    }

private:
    void advance_tile() noexcept {
        if (mural == Phase::Rising) {
            ++alpha;
            if (alpha >= 128) mural = Phase::Full;
        } else if (mural == Phase::Falling) {
            if (alpha > 0) --alpha;
            if (alpha == 0) mural = Phase::Hidden;
        } else {
            // Remaining tiles still reset alpha on the frame the mural disappears.
            alpha = 128;
        }
    }
};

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
    TitleFades fades{};

    void reset() noexcept {
        phase = Phase::Load;
        remaining = 0;
        fades = {};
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
