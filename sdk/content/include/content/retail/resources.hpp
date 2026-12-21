#pragma once

#include <content/retail/messages.hpp>

namespace content::retail {

struct ResourceTable {
    const MessageTable first, second;
};

ResourceTable parse_resources(std::span<const std::byte> bytes);
std::vector<std::byte> encode_resources(const ResourceTable& table);

} // namespace content::retail
