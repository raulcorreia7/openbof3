#pragma once

#include <cstdint>

namespace bof3 {

// Block actor collision, destination path probing and push responses.
// All behavior is explicit-argument and owned per world; no mutable globals.
struct BlockMotion {
    enum class Response : std::uint8_t { Slide, Shatter };
    enum class FlagAction : std::uint8_t { None, Set, Clear };

    struct PathProbe {
        std::int32_t x{}, y{};
        int (*find)(int x, int y, int reach){};
        void (*signal)(unsigned slot){};
        int (*solid)(int cell_x, int cell_y){};
        int (*height)(std::int32_t x, std::int32_t y){};
    };

    struct CellEffects {
        void (*height_set)(int x, int y, unsigned value){};
        unsigned (*cell_get)(int x, int y){};
        void (*cell_set)(int x, int y, unsigned code){};
    };

    struct Push {
        unsigned direction{};
        int vx{}, vy{};
        unsigned timer{};
        std::int32_t move_x{}, move_y{};
    };

    struct Slide {
        std::int32_t x{}, y{};
        unsigned timer{};
        bool finished{};
        FlagAction flag{FlagAction::None};
    };

    struct Shatter {
        unsigned timer{};
        bool clear{};
    };

    struct Start {
        unsigned direction{};
        int tint_r{}, tint_g{}, tint_b{};
        unsigned voice_flags{};
        unsigned scratch_row{};
        unsigned param{};
        unsigned mode{};
    };

    static constexpr unsigned kFacingUp = 1;
    static constexpr int kTintDelta = -0x80;
    static constexpr unsigned kVoiceFlags = 1;
    static constexpr unsigned kPushTicks = 16;
    static constexpr int kPushSpeed = 2;
    static constexpr unsigned kBlockHeight = 0x10;
    static constexpr unsigned kBlockCode = 0x11;
    static constexpr std::int32_t kAngelX = (17 << 16) + 0x8000;
    static constexpr std::int32_t kAngelY = (74 << 16) + 0x8000;

    bool (*solid)(unsigned cell_code) noexcept = [](unsigned code) noexcept {
        const unsigned low = code & 0xFFu;
        const unsigned high = code & 0xF0u;
        return low != 0u && low != 0xC0u && high != 0x80u && high != 0xA0u && low != 0x20u;
    };

    Response (*push_response)(bool blocked) noexcept = [](bool blocked) noexcept {
        return blocked ? Response::Shatter : Response::Slide;
    };

    Push (*push)(unsigned facing, int offset_x, int offset_y, std::int32_t pos_x, std::int32_t pos_y) noexcept =
        [](unsigned facing, int offset_x, int offset_y, std::int32_t pos_x, std::int32_t pos_y) noexcept {
            const int vx = offset_x * kPushSpeed;
            const int vy = offset_y * kPushSpeed;
            const auto step = static_cast<std::int32_t>(kPushTicks);
            return Push{facing,
                        vx,
                        vy,
                        kPushTicks,
                        static_cast<std::int32_t>(pos_x + vx * step),
                        static_cast<std::int32_t>(pos_y + vy * step)};
        };

    Slide (*slide)(std::int32_t x, std::int32_t y, int vx, int vy, unsigned timer, bool angel_area) noexcept =
        [](std::int32_t x, std::int32_t y, int vx, int vy, unsigned timer, bool angel_area) noexcept {
            const unsigned next = static_cast<std::uint8_t>(timer - 1u);
            const auto moved_x = static_cast<std::int32_t>(x + vx);
            const auto moved_y = static_cast<std::int32_t>(y + vy);
            Slide result{moved_x, moved_y, next, next == 0u, FlagAction::None};
            if (result.finished && angel_area) {
                result.flag = moved_x == kAngelX && moved_y == kAngelY ? FlagAction::Set : FlagAction::Clear;
            }
            return result;
        };

    Shatter (*shatter)(unsigned timer) noexcept = [](unsigned timer) noexcept {
        const unsigned next = static_cast<std::uint8_t>(timer - 1u);
        return Shatter{next, next == 0u};
    };

    Start (*start)(unsigned mode, unsigned param) noexcept = [](unsigned mode, unsigned param) noexcept {
        return Start{kFacingUp,   kTintDelta,
                     kTintDelta,  kTintDelta,
                     kVoiceFlags, static_cast<std::uint8_t>(param),
                     0u,          static_cast<std::uint8_t>(mode + 1u)};
    };

    bool (*blocked)(PathProbe) noexcept = [](PathProbe probe) noexcept {
        const unsigned index = static_cast<unsigned>(probe.find(probe.x, probe.y, 1)) & 0xFFu;
        if (index != 0xFFu) probe.signal(index);

        const auto base_x = static_cast<std::int32_t>(static_cast<std::uint32_t>(probe.x) & 0xFFFF0000u);
        const auto base_y = static_cast<std::int32_t>(static_cast<std::uint32_t>(probe.y) & 0xFFFF0000u);
        const int cell_x =
            static_cast<std::int16_t>(static_cast<std::uint16_t>(static_cast<std::uint32_t>(base_x) >> 16));
        const int cell_y =
            static_cast<std::int16_t>(static_cast<std::uint16_t>(static_cast<std::uint32_t>(base_y) >> 16));
        const int next_x = static_cast<std::int16_t>(static_cast<std::uint16_t>(cell_x) + 1u);
        const int next_y = static_cast<std::int16_t>(static_cast<std::uint16_t>(cell_y) + 1u);
        const auto one_x = static_cast<std::int32_t>(static_cast<std::uint32_t>(base_x) + 0x10000u);
        const auto one_y = static_cast<std::int32_t>(static_cast<std::uint32_t>(base_y) + 0x10000u);

        if (probe.solid(cell_x, cell_y)) return true;
        const int dist0 = static_cast<std::int16_t>(probe.height(base_x, base_y));
        if (probe.solid(next_x, cell_y)) return true;
        const int dist1 = static_cast<std::int16_t>(probe.height(one_x, base_y));
        if (probe.solid(cell_x, next_y)) return true;
        const int dist2 = static_cast<std::int16_t>(probe.height(base_x, one_y));
        if (probe.solid(next_x, next_y)) return true;
        const int dist3 = static_cast<std::int16_t>(probe.height(one_x, one_y));
        return dist0 != dist1 || dist0 != dist2 || dist0 != dist3;
    };

private:
    // The high bytes retain their slot even if an aligned edge skips a neighbour.
    static void visit_cells(std::int32_t fixed_x, std::int32_t fixed_y, auto visit) noexcept {
        const int x = fixed_x >> 16;
        const int y = fixed_y >> 16;
        const bool right = static_cast<std::uint16_t>(fixed_x) != 0u;
        const bool below = static_cast<std::uint16_t>(fixed_y) != 0u;
        const auto nx = static_cast<std::int16_t>(x + 1);
        const auto ny = static_cast<std::int16_t>(y + 1);
        visit(x, y, 0u);
        if (right) visit(nx, y, 8u);
        if (below) visit(x, ny, 16u);
        if (right && below) visit(nx, ny, 24u);
    }

public:
    std::uint32_t (*claim)(std::int32_t, std::int32_t, CellEffects) noexcept =
        [](std::int32_t fixed_x, std::int32_t fixed_y, CellEffects fx) noexcept {
            std::uint32_t saved{};
            visit_cells(fixed_x, fixed_y, [&](int x, int y, unsigned shift) {
                fx.height_set(x, y, kBlockHeight);
                saved |= (fx.cell_get(x, y) & 0xFFu) << shift;
                fx.cell_set(x, y, kBlockCode);
            });
            return saved;
        };

    void (*release)(std::int32_t, std::int32_t, std::uint32_t, CellEffects) noexcept =
        [](std::int32_t fixed_x, std::int32_t fixed_y, std::uint32_t saved, CellEffects fx) noexcept {
            visit_cells(fixed_x, fixed_y, [&](int x, int y, unsigned shift) {
                fx.height_set(x, y, 0u);
                fx.cell_set(x, y, (saved >> shift) & 0xFFu);
            });
        };

    [[nodiscard]] bool valid() const noexcept {
        return solid && push_response && push && slide && shatter && start && blocked && claim && release;
    }
};

} // namespace bof3
