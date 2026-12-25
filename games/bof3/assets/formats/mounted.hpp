#pragma once

#include <bof3/assets/formats/registry.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/vfs/vfs.hpp>

namespace bof3::assets::formats {

using ::core::u16;
using ::core::u32;
using ::core::usize;
// Read through a single open source. Callers set the budget before allocation.
std::expected<std::vector<std::byte>, io::VfsError> ReadAsset(const io::Vfs& files, std::string_view path, usize limit);

// Mount errors propagate unchanged. Malformed bytes throw the codec's usual exception.
std::expected<std::any, io::VfsError> DecodeAsset(const io::Vfs& files, std::string_view path, usize limit,
                                                  const Format& format, u16 type = 0, u32 address = 0);

} // namespace bof3::assets::formats
