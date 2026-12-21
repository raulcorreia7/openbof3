#pragma once

#include <content/retail/registry.hpp>
#include <foundation/base/scalars.hpp>
#include <foundation/io/vfs.hpp>

namespace content::retail {

using namespace foundation::scalars;

// Read through a single open source. Callers set the budget before allocation.
std::expected<std::vector<std::byte>, foundation::io::vfs_error> read_asset(const foundation::io::vfs& files,
                                                                            std::string_view path, usize limit);

// Mount errors propagate unchanged. Malformed bytes throw the codec's usual exception.
std::expected<std::any, foundation::io::vfs_error> decode_asset(const foundation::io::vfs& files, std::string_view path,
                                                                usize limit, const Format& format, u16 type = 0,
                                                                u32 address = 0);

} // namespace content::retail
