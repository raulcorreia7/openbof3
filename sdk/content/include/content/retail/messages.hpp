#pragma once

#include <foundation/base/scalars.hpp>

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace content::retail {

using namespace foundation::scalars;

struct MessageTable {
    const std::vector<std::optional<usize>> slots;
    const std::vector<std::vector<std::byte>> messages;
};

MessageTable parse_messages(std::span<const std::byte> bytes);
std::vector<std::byte> encode_messages(const MessageTable& table);

} // namespace content::retail
