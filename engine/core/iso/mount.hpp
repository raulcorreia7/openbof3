#pragma once

#include <engine/core/scalars.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <expected>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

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

// Detects the ISO-9660 sector layout (2048, 2336 Mode-2, 2352 Mode-2, or 2352 Mode-1) by probing
// the Primary Volume Descriptor at logical sector 16.
[[nodiscard]] std::expected<IsoSectorLayout, io::VfsError> DetectIsoLayout(const io::ByteSource& backing);

// Copies a byte range from a strided optical image backing into contiguous logical sector bytes.
[[nodiscard]] bool CopyStridedBulk(const io::ByteSource& backing, IsoSectorLayout layout, core::u64 lba,
                                   core::usize sector_bytes, bool use_subheader, core::u64 offset,
                                   core::MutByteSpan dst);

// Mounts any ISO-9660 / CD-ROM Mode-2 optical image (.cue, .bin, .iso, .img across 2048/2336/2352
// sector strides) as a read-only io::Mount. Paths are normalized to lowercase with ";1" version
// suffixes stripped. Form-1 files are exposed as 2048-byte-sector logical ByteSources; Mode-2
// Form-2 / XA stream entries are exposed as canonical 2336-byte subheader+payload ByteSources.
[[nodiscard]] std::expected<std::shared_ptr<const io::Mount>, io::VfsError>
MakeIsoMount(const std::filesystem::path& path);

struct IsoFileRecord {
    std::string path;
    core::u32 lba = 0u;
    core::u32 size = 0u;
};

// Mounts an already-opened ISO-9660 / Mode-2 optical image ByteSource.
// When out_entries is non-null, receives the normalized lowercase file records from the same directory walk.
[[nodiscard]] std::expected<std::shared_ptr<const io::Mount>, io::VfsError>
MakeIsoMount(std::shared_ptr<const io::ByteSource> backing, std::vector<IsoFileRecord>* out_entries = nullptr);

// Resolves a CUE sheet's first Track 1 FILE target relative to the CUE directory.
// Returns std::nullopt if the file is not a CUE sheet; returns VfsError if the CUE is invalid or
// its track file cannot be found.
[[nodiscard]] std::expected<std::filesystem::path, io::VfsError>
ResolveCueTrackPath(const std::filesystem::path& cue_path);

} // namespace platform
