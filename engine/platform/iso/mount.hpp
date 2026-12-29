#pragma once

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/error.hpp>

#include <filesystem>
#include <memory>
#include <vector>

namespace io {
class ByteSource;
class Mount;
} // namespace io

namespace platform {

inline constexpr core::usize kIsoSectorBytes = 2048u;
inline constexpr core::usize kMode2SectorBytes = 2336u;
inline constexpr core::usize kRawSectorBytes = 2352u;
inline constexpr core::u32 kRawMode2SubheaderOffset = 16u;
inline constexpr core::u32 kRawMode2DataOffset = 24u;
inline constexpr core::u32 kRawMode1DataOffset = 16u;
inline constexpr core::u32 kMode2DataOffset = 8u;

struct IsoSectorLayout {
    core::u32 stride = static_cast<core::u32>(kIsoSectorBytes);
    core::u32 data_offset = 0u;

    [[nodiscard]] constexpr core::u64 SectorOffset(core::u64 lba) const noexcept { return lba * stride + data_offset; }

    [[nodiscard]] constexpr core::u64 SubheaderOffset(core::u64 lba) const noexcept {
        return lba * stride + (stride - static_cast<core::u32>(kMode2SectorBytes));
    }

    [[nodiscard]] constexpr bool HasMode2Subheader() const noexcept {
        return (stride == static_cast<core::u32>(kRawSectorBytes) && data_offset == kRawMode2DataOffset) ||
               (stride == static_cast<core::u32>(kMode2SectorBytes) && data_offset == kMode2DataOffset);
    }
};

[[nodiscard]] core::Expected<IsoSectorLayout, io::VfsError> DetectIsoLayout(const io::ByteSource& backing);

[[nodiscard]] bool CopyStridedBulk(const io::ByteSource& backing, IsoSectorLayout layout, core::u64 lba,
                                   core::usize sector_bytes, bool use_subheader, core::u64 offset,
                                   core::MutByteSpan dst);

// Lowercase paths with ";1" stripped. Form-1 exposes 2048B sectors; Mode-2/XA exposes 2336B subheader+payload.
[[nodiscard]] core::Expected<std::shared_ptr<const io::Mount>, io::VfsError>
MakeIsoMount(const std::filesystem::path& path);

struct IsoFileRecord {
    core::Str path;
    core::u32 lba = 0u;
    core::u32 size = 0u;
};

[[nodiscard]] core::Expected<std::shared_ptr<const io::Mount>, io::VfsError>
MakeIsoMount(std::shared_ptr<const io::ByteSource> backing, std::vector<IsoFileRecord>* out_entries = nullptr);

[[nodiscard]] core::Expected<std::filesystem::path, io::VfsError>
ResolveCueTrackPath(const std::filesystem::path& cue_path);

} // namespace platform
