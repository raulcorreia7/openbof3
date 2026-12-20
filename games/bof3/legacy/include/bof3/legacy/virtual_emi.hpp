#pragma once

#include <content/retail/emi.hpp>
#include <foundation/io/vfs.hpp>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <limits>
#include <string>
#include <string_view>

namespace content::retail {
struct Format;
}

namespace bof3::legacy {

// Host classification for one parsed EMI slot. Table and Data slots may be overlaid from data
// mounts; OpaqueCode slots keep their original bytes and reject overlays.
enum class EmiSlotKind : std::uint8_t {
    Table,
    Data,
    OpaqueCode,
};

using EmiSlotClassifier = std::function<EmiSlotKind(std::size_t slot, const content::retail::EmiEntry& entry)>;

// Rebuild lets a replacement change payload length and reflows later slots. Fixed requires every
// replacement to keep its original payload length so offsets and archive size stay unchanged.
enum class EmiLayout : std::uint8_t {
    Rebuild,
    Fixed,
};

struct VirtualEmiOptions {
    // Per-file cap; the EMI table stores 32-bit payload sizes.
    std::uint64_t max_overlay_bytes = std::numeric_limits<std::uint32_t>::max();
    std::uint64_t max_total_overlay_bytes = std::uint64_t{256} * 1024 * 1024;
    EmiLayout layout = EmiLayout::Rebuild;
};

enum class VirtualEmiErrorCode : std::uint8_t {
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

// Shared slot policy for the comparison importer and the campaign session loader. Code, auxiliary
// modules, reserved areas and unknown placements are opaque and cannot be replaced from a data
// mount; known table and data placements retain their original decoder.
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
                    const EmiSlotClassifier& classify, VirtualEmiOptions options = {});

struct VirtualEmiResolution {
    content::retail::EmiArchive archive;
    std::uint64_t overlay_bytes = 0;
};

// Runs the shared slot policy over the archive, validates each replaced payload with the format
// and original header shape selected before replacement, and reports the overlay bytes read.
[[nodiscard]] std::expected<VirtualEmiResolution, VirtualEmiError>
resolve_policy_virtual_emi(content::retail::EmiArchive base, const foundation::io::vfs& files,
                           std::string_view archive_path, VirtualEmiOptions options = {});

} // namespace bof3::legacy
