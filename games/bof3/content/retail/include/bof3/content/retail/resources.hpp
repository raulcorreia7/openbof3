#pragma once

#include <bof3/content/retail/messages.hpp>

namespace bof3::retail {

struct ResourceTable {
    const MessageTable first, second;
};

ResourceTable ParseResources(std::span<const std::byte> bytes);
std::vector<std::byte> EncodeResources(const ResourceTable& table);

} // namespace bof3::retail
