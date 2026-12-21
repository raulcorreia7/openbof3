#pragma once

#include <foundation/base/strings.hpp>
#include <foundation/base/types.hpp>
#include <foundation/io/source.hpp>

#include <filesystem>
#include <memory>

namespace bof3::legacy::disc {

using namespace foundation::types;
inline constexpr usize sector_bytes = 2048;

struct SectorLayout {
    u32 stride;
    u32 data_offset;

    [[nodiscard]] constexpr u64 offset(u64 sector) const noexcept { return sector * stride + data_offset; }
    [[nodiscard]] constexpr bool has_xa() const noexcept {
        return (stride == 2352 && data_offset == 24) || (stride == 2336 && data_offset == 8);
    }
};

struct Image {
    std::filesystem::path path;
    std::shared_ptr<const foundation::io::byte_source> source;
    SectorLayout layout;
    u32 root_lba;
    u32 root_size;
};

enum class Tree : u8 { None, Complete, Partial, BinOnly };

struct Location {
    std::filesystem::path folder;
    Opt<Image> image;
    Tree tree = Tree::None;
};

[[nodiscard]] Str lowercase(StrView text);
[[nodiscard]] Expected<Location, Str> locate(StrView path, StrView boot_exe);

} // namespace bof3::legacy::disc
