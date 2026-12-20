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

namespace bof3::legacy {

// Host classification for one parsed EMI slot. Table and Data slots may be overlaid from data
// mounts; OpaqueCode slots keep their original bytes and reject overlays.
enum class EmiSlotKind : std::uint8_t {
    Table,
    Data,
    OpaqueCode,
};

using EmiSlotClassifier = std::function<EmiSlotKind(std::size_t slot, const content::retail::EmiEntry& entry)>;

struct VirtualEmiOptions {
    // Per-file cap; the EMI table stores 32-bit payload sizes.
    std::uint64_t max_overlay_bytes = std::numeric_limits<std::uint32_t>::max();
    std::uint64_t max_total_overlay_bytes = std::uint64_t{256} * 1024 * 1024;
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

// Applies sparse data-mount overlays at emi/<normalized archive_path>/<decimal slot>.bin from
// the read-only VFS to an already parsed EMI archive. Overlays may resize a payload and update
// its derived size and first-word table fields; unknown table fields, padding and untouched
// slots stay unchanged. Overlays for OpaqueCode slots are refused, overlay bytes are never
// executed, and failure returns no partial result. Passing an lvalue copies it before any edit,
// while std::move avoids that copy.
[[nodiscard]] std::expected<content::retail::EmiArchive, VirtualEmiError>
resolve_virtual_emi(content::retail::EmiArchive base, const foundation::io::vfs& files, std::string_view archive_path,
                    const EmiSlotClassifier& classify, VirtualEmiOptions options = {});

} // namespace bof3::legacy
