#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace content::retail {

struct MessageTable {
    const std::vector<std::optional<std::size_t>> slots;
    const std::vector<std::vector<std::byte>> messages;
};

MessageTable parse_messages(std::span<const std::byte> bytes);
std::vector<std::byte> encode_messages(const MessageTable& table);

} // namespace content::retail
