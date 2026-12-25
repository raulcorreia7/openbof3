#pragma once

#include <bof3/assets/formats/emi.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <expected>
#include <functional>
#include <limits>
#include <span>
#include <string>
#include <string_view>

namespace bof3::assets::formats {
struct Format;
}

namespace bof3::assets::import {

using core::u32;
using core::u64;
using core::u8;
using core::usize;

// Host classification for one parsed EMI slot. Table and Data slots may be overlaid from data
// mounts; OpaqueCode slots keep their original bytes and reject overlays.
enum class EmiSlotKind : u8 {
    Table,
    Data,
    OpaqueCode,
};

using EmiSlotClassifier = std::function<EmiSlotKind(usize slot, const bof3::assets::formats::EmiEntry& entry)>;

// Rebuild lets a replacement change payload length and reflows later slots. Fixed requires every
// replacement to keep its original payload length so offsets and archive size stay unchanged.
enum class EmiLayout : u8 {
    Rebuild,
    Fixed,
};

inline constexpr u64 kDefaultMaxTotalOverlayBytes = u64{256} * 1024 * 1024;

struct VirtualEmiOptions {
    // Per-file cap; the EMI table stores 32-bit payload sizes.
    u64 max_overlay_bytes = std::numeric_limits<u32>::max();
    u64 max_total_overlay_bytes = kDefaultMaxTotalOverlayBytes;
    EmiLayout layout = EmiLayout::Rebuild;
    // Only actor edits need the original SLUS_004.22. The span must outlive composition.
    using Executable = std::expected<std::span<const std::byte>, std::string>;
    std::function<Executable()> read_executable{};
};

enum class VirtualEmiErrorCode : u8 {
    InvalidArgument,
    InvalidPath,
    InvalidOverlay,
    AmbiguousOverlay,
    NotReplaceable,
    OversizeOverlay,
    IoFailed,
};

struct VirtualEmiError {
    VirtualEmiErrorCode code = VirtualEmiErrorCode::InvalidArgument;
    std::string message;
};

// Shared slot policy for the comparison importer and the campaign session loader. Opaque slots have no generic
// decoder. A validated area archive can expose its grid and actor operands as typed data.
struct EmiSlotClassification {
    EmiSlotKind kind = EmiSlotKind::OpaqueCode;
    const bof3::assets::formats::Format* format = nullptr;
};

[[nodiscard]] EmiSlotClassification ClassifyEmiSlot(const bof3::assets::formats::EmiEntry& entry);

// Applies sparse data-mount overlays at emi/<normalized archive_path>/<decimal slot>.bin from
// the read-only VFS to an already parsed EMI archive. Overlays may resize a payload and update
// its derived size and first-word table fields unless options.layout is EmiLayout::Fixed, which
// requires each replacement to keep the original payload length; unknown table fields, padding
// and untouched slots stay unchanged. Overlays for OpaqueCode slots are refused, overlay bytes
// are never executed, and failure returns no partial result. Passing an lvalue copies it before
// any edit, while std::move avoids that copy.
[[nodiscard]] std::expected<bof3::assets::formats::EmiArchive, VirtualEmiError>
ResolveVirtualEmi(bof3::assets::formats::EmiArchive base, const io::Vfs& files, std::string_view archive_path,
                  const EmiSlotClassifier& classify, const VirtualEmiOptions& options = {});

struct VirtualEmiResolution {
    bof3::assets::formats::EmiArchive archive;
    u64 overlay_bytes = 0;
};

// Runs the shared slot policy over the archive, validates each replaced payload with the format
// and original header shape selected before replacement, and reports the overlay bytes read.
[[nodiscard]] std::expected<VirtualEmiResolution, VirtualEmiError>
ResolvePolicyVirtualEmi(bof3::assets::formats::EmiArchive base, const io::Vfs& files, std::string_view archive_path,
                        const VirtualEmiOptions& options = {});

} // namespace bof3::assets::import
