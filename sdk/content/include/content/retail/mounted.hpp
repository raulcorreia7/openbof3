#pragma once

#include <content/retail/registry.hpp>
#include <foundation/io/vfs.hpp>

namespace content::retail {

// Read through a single open source. Callers set the budget before allocation.
std::expected<std::vector<std::byte>, foundation::io::vfs_error> read_asset(const foundation::io::vfs& files,
                                                                            std::string_view path, std::size_t limit);

// Mount errors propagate unchanged. Malformed bytes throw the codec's usual exception.
std::expected<std::any, foundation::io::vfs_error> decode_asset(const foundation::io::vfs& files, std::string_view path,
                                                                std::size_t limit, const Format& format,
                                                                std::uint16_t type = 0, std::uint32_t address = 0);

} // namespace content::retail
