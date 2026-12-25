#pragma once

#include <bof3/assets/formats/messages.hpp>

namespace bof3::assets::formats {

struct ResourceTable {
    const MessageTable first, second;
};

ResourceTable ParseResources(std::span<const std::byte> bytes);
std::vector<std::byte> EncodeResources(const ResourceTable& table);

} // namespace bof3::assets::formats
