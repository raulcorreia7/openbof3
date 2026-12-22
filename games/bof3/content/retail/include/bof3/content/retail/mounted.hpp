#pragma once

#include <bof3/content/retail/registry.hpp>
#include <engine/base/io/vfs.hpp>
#include <engine/base/scalars.hpp>

namespace bof3::retail {

using namespace core;

// Read through a single open source. Callers set the budget before allocation.
std::expected<std::vector<std::byte>, io::vfs_error> read_asset(const io::vfs& files, std::string_view path,
                                                                usize limit);

// Mount errors propagate unchanged. Malformed bytes throw the codec's usual exception.
std::expected<std::any, io::vfs_error> decode_asset(const io::vfs& files, std::string_view path, usize limit,
                                                    const Format& format, u16 type = 0, u32 address = 0);

} // namespace bof3::retail
