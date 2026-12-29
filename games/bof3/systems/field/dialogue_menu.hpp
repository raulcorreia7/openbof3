#pragma once

#include <bof3/assets/schema/types.hpp>

namespace bof3 {

// Default presentation paging limits for dialogue windows.
struct DialogueMenu {
    usize lines_per_page{3};
    usize choices_per_page{8};
};

} // namespace bof3
