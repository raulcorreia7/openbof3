#pragma once

#include <content/retail/emi.hpp>
#include <foundation/base/scalars.hpp>
#include <foundation/io/vfs.hpp>

#include <expected>
#include <functional>
#include <limits>
#include <span>
#include <string>
#include <string_view>

namespace content::retail {
struct Format;
}

namespace bof3::legacy {

using foundation::scalars::u32;
using foundation::scalars::u64;
using foundation::scalars::u8;
using foundation::scalars::usize;

// Host classification for one parsed EMI slot. Table and Data slots may be overlaid from data
// mounts; OpaqueCode slots keep their original bytes and reject overlays.
enum class EmiSlotKind : u8 {
    Table,
    Data,
    OpaqueCode,
};

using EmiSlotClassifier = std::function<EmiSlotKind(usize slot, const content::retail::EmiEntry& entry)>;

// Rebuild lets a replacement change payload length and reflows later slots. Fixed requires every
// replacement to keep its original payload length so offsets and archive size stay unchanged.
enum class EmiLayout : u8 {
    Rebuild,
    Fixed,
};

struct VirtualEmiOptions {
    // Per-file cap; the EMI table stores 32-bit payload sizes.
    u64 max_overlay_bytes = std::numeric_limits<u32>::max();
    u64 max_total_overlay_bytes = u64{256} * 1024 * 1024;
    EmiLayout layout = EmiLayout::Rebuild;
    // Only actor edits need the original SLUS_004.22. The span must outlive composition.
    using Executable = std::expected<std::span<const std::byte>, std::string>;
    std::function<Executable()> read_executable{};
};

enum class VirtualEmiErrorCode : u8 {
    invalid_argument,
    invalid_path,
    invalid_overlay,
    ambiguous_overlay,
    not_replaceable,
    oversize_overlay,
    io_failed,
};

struct VirtualEmiError {
    VirtualEmiErrorCode code = VirtualEmiErrorCode::invalid_argument;
    std::string message;
};

// Shared slot policy for the comparison importer and the campaign session loader. Opaque slots have no generic
// decoder. A validated area archive can expose its grid and actor operands as typed data.
struct EmiSlotClassification {
    EmiSlotKind kind = EmiSlotKind::OpaqueCode;
    const content::retail::Format* format = nullptr;
};

[[nodiscard]] EmiSlotClassification classify_emi_slot(const content::retail::EmiEntry& entry);

// Applies sparse data-mount overlays at emi/<normalized archive_path>/<decimal slot>.bin from
// the read-only VFS to an already parsed EMI archive. Overlays may resize a payload and update
// its derived size and first-word table fields unless options.layout is EmiLayout::Fixed, which
// requires each replacement to keep the original payload length; unknown table fields, padding
// and untouched slots stay unchanged. Overlays for OpaqueCode slots are refused, overlay bytes
// are never executed, and failure returns no partial result. Passing an lvalue copies it before
// any edit, while std::move avoids that copy.
[[nodiscard]] std::expected<content::retail::EmiArchive, VirtualEmiError>
resolve_virtual_emi(content::retail::EmiArchive base, const foundation::io::vfs& files, std::string_view archive_path,
                    const EmiSlotClassifier& classify, const VirtualEmiOptions& options = {});

struct VirtualEmiResolution {
    content::retail::EmiArchive archive;
    u64 overlay_bytes = 0;
};

// Runs the shared slot policy over the archive, validates each replaced payload with the format
// and original header shape selected before replacement, and reports the overlay bytes read.
[[nodiscard]] std::expected<VirtualEmiResolution, VirtualEmiError>
resolve_policy_virtual_emi(content::retail::EmiArchive base, const foundation::io::vfs& files,
                           std::string_view archive_path, const VirtualEmiOptions& options = {});

} // namespace bof3::legacy
