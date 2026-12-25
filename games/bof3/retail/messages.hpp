#pragma once

#include <engine/core/scalars.hpp>

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace bof3::retail {

using namespace core;

struct MessageTable {
    const std::vector<std::optional<usize>> slots;
    const std::vector<std::vector<std::byte>> messages;
};

MessageTable ParseMessages(std::span<const std::byte> bytes);
std::vector<std::byte> EncodeMessages(const MessageTable& table);

} // namespace bof3::retail
