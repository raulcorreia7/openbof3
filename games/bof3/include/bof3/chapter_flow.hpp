#pragma once

#include <cstdint>

namespace bof3 {

// Area entry consumes a deferred advance. An explicit start may still open
// the title chapter, and loading a saved chapter bypasses the opening entirely.
struct ChapterFlow {
    enum class Route : std::uint8_t { Start, Advance };

    struct Opening {
        unsigned chapter{}, scene{}, step{}, timer{};
        std::uint32_t local_flags{};
    };

    [[nodiscard]] static constexpr Opening original(unsigned chapter, Route route) noexcept {
        constexpr unsigned title = 16;
        if (route == Route::Advance) {
            ++chapter;
            if (chapter == title) ++chapter;
        }
        return {chapter};
    }

    decltype(&original) select{original};
};

} // namespace bof3
