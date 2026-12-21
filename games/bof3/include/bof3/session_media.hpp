#pragma once

#include <bof3/types.hpp>

#include <cstddef>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace bof3 {

// Views are call-scoped. The provider publishes a complete replacement set atomically.
struct SessionArchive {
    std::string_view path;
    std::span<const std::byte> bytes;
};

struct SessionDisc {
    // Limit original reads before allocation, including the remaining budget of a multi-file load.
    static constexpr usize default_budget = 256U * 1024U * 1024U;

    void* source{};
    bool (*read)(void*, std::string_view, usize available, std::vector<std::byte>&, std::string&) noexcept {};
    bool (*replace)(void*, std::span<const SessionArchive>, std::string&) noexcept {};
    usize byte_budget{default_budget};
};

} // namespace bof3
