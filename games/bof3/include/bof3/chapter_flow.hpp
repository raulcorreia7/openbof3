#pragma once

#include <bof3/types.hpp>

namespace bof3 {

// Area entry consumes a deferred advance. An explicit start may still open
// the title chapter, and loading a saved chapter bypasses the opening entirely.
struct ChapterFlow {
    enum class Route : u8 { Start, Advance };

    struct Opening {
        u32 chapter{}, scene{}, step{}, timer{};
        u32 local_flags{};
    };

    [[nodiscard]] static constexpr Opening Original(u32 chapter, Route route) noexcept {
        constexpr u32 kTitle = 16;
        if (route == Route::Advance) {
            ++chapter;
            if (chapter == kTitle) ++chapter;
        }
        return {chapter};
    }

    decltype(&Original) select{Original};
};

} // namespace bof3
