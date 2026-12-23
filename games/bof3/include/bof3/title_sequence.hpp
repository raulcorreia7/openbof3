#pragma once

#include <bof3/types.hpp>

#include <algorithm>
#include <array>

namespace bof3 {

struct TitleFades {
    static constexpr u32 kInitialScroll = 200u;
    static constexpr u32 kPulsePeriod = 64u;
    static constexpr u32 kMarkerBrightnessScale = 4u;
    static constexpr usize kTileCount = 4u;
    static constexpr i32 kViewportWidth = 320;
    static constexpr i32 kTileStride = 255;
    static constexpr i32 kTileWidth = 256;
    static constexpr u32 kScrollSkipDivisor = 640u;
    static constexpr u32 kMaxAlpha = 128u;
    static constexpr u32 kPrimaryRiseStep = 4u;

    enum class Phase : u8 { Hidden, Rising, Full, Falling };
    Phase mural{}, prompt{};
    u32 scroll{}, alpha{}, primary{}, secondary{}, pulse{};

    void begin() noexcept { *this = {.mural = Phase::Rising, .scroll = kInitialScroll}; }

    void OpenPrompt() noexcept {
        mural = Phase::Falling;
        prompt = Phase::Rising;
    }

    [[nodiscard]] bool PromptOpen() const noexcept { return mural == Phase::Hidden && prompt == Phase::Full; }

    [[nodiscard]] i32 MarkerBrightness() const noexcept {
        if (!PromptOpen()) return -1;
        return static_cast<i32>(std::min(pulse, kPulsePeriod - pulse) * kMarkerBrightnessScale);
    }

    // Each visible tile advances the shared fade, including tiles in a wider viewport.
    [[nodiscard]] std::array<u32, kTileCount> Advance(i32 left) noexcept {
        std::array<u32, kTileCount> tiles{};
        if (mural != Phase::Hidden) {
            scroll += 2;
            bool visible = false;
            for (u32 i = 0; i < tiles.size(); ++i) {
                const i32 right =
                    kViewportWidth - static_cast<i32>(scroll) + kTileStride * static_cast<i32>(i) + kTileWidth;
                if (i < scroll / kScrollSkipDivisor && right <= left) continue;
                visible = true;
                AdvanceTile();
                if (mural != Phase::Hidden) tiles[i] = alpha;
            }
            // Custom durations can scroll the entire mural away before Start.
            if (!visible && mural == Phase::Falling) {
                alpha = 0;
                mural = Phase::Hidden;
            }
        }
        if (prompt == Phase::Rising) {
            primary = std::min(primary + kPrimaryRiseStep, kMaxAlpha);
            secondary = std::min(secondary + 2, kMaxAlpha);
            if (primary == kMaxAlpha && secondary == kMaxAlpha) prompt = Phase::Full;
        }
        pulse = PromptOpen() ? (pulse + 1) % kPulsePeriod : 0;
        return tiles;
    }

private:
    void AdvanceTile() noexcept {
        if (mural == Phase::Rising) {
            ++alpha;
            if (alpha >= kMaxAlpha) mural = Phase::Full;
        } else if (mural == Phase::Falling) {
            if (alpha > 0) --alpha;
            if (alpha == 0) mural = Phase::Hidden;
        } else {
            // Remaining tiles still reset alpha on the frame the mural disappears.
            alpha = kMaxAlpha;
        }
    }
};

// Title time advances on frontend dispatches, including a dispatch that consumes Start.
struct TitleSequence {
    enum class Phase : u8 { Load, Mural, Banner, Prompt, Attract, Watch, Return, Leave };
    enum class Action : u8 {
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
        static constexpr u32 kDefaultBannerTicks = 360u;
        static constexpr u32 kDefaultPromptTicks = 900u;
        u32 banner{kDefaultBannerTicks};
        u32 prompt{kDefaultPromptTicks};
    };

    Phase phase = Phase::Load;
    u32 remaining = 0;
    Timing timing{};
    TitleFades fades{};

    void Reset() noexcept {
        phase = Phase::Load;
        remaining = 0;
        fades = {};
    }

    [[nodiscard]] Action Advance(const Input& input) noexcept {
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
