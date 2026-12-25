#pragma once

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/source.hpp>

#include <filesystem>
#include <memory>

namespace bof3::assets::import::disc {

using ::core::Expected;
using ::core::Opt;
using ::core::Str;
using ::core::StrView;
using ::core::u32;
using ::core::u64;
using ::core::u8;
using ::core::usize;
inline constexpr usize kSectorBytes = 2048;
inline constexpr u32 kRawSectorStride = 2352;
inline constexpr u32 kRawXaDataOffset = 24;
inline constexpr u32 kRawIsoDataOffset = 16;
inline constexpr u32 kMode2SectorStride = 2336;
inline constexpr u32 kMode2XaDataOffset = 8;

struct SectorLayout {
    u32 stride;
    u32 data_offset;

    [[nodiscard]] constexpr u64 Offset(u64 sector) const noexcept { return sector * stride + data_offset; }
    [[nodiscard]] constexpr bool HasXa() const noexcept {
        return (stride == kRawSectorStride && data_offset == kRawXaDataOffset) ||
               (stride == kMode2SectorStride && data_offset == kMode2XaDataOffset);
    }
};

struct Image {
    std::filesystem::path path;
    std::shared_ptr<const io::ByteSource> source;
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

[[nodiscard]] Str Lowercase(StrView text);
[[nodiscard]] Expected<Location, Str> Locate(StrView path, StrView boot_exe);

} // namespace bof3::assets::import::disc
