#include <bof3/legacy/virtual_emi.hpp>
#include <foundation/io/path.hpp>
#include <foundation/io/source.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bof3::legacy {
namespace {

using content::retail::EmiArchive;
using foundation::io::vfs_error;

[[nodiscard]] std::unexpected<VirtualEmiError> fail(VirtualEmiErrorCode code, std::string message) {
    return std::unexpected(VirtualEmiError{code, std::move(message)});
}

[[nodiscard]] std::string_view vfs_error_name(vfs_error error) {
    switch (error) {
    case vfs_error::invalid_path:
        return "invalid path";
    case vfs_error::not_found:
        return "not found";
    case vfs_error::ambiguous:
        return "ambiguous";
    case vfs_error::out_of_range:
        return "out of range";
    case vfs_error::denied:
        return "denied";
    case vfs_error::corrupt:
        return "corrupt";
    case vfs_error::too_large:
        return "too large";
    case vfs_error::io:
        return "io error";
    case vfs_error::unsynced:
        return "unsynced";
    }
    return "unknown";
}

[[nodiscard]] VirtualEmiErrorCode map_vfs_error(vfs_error error) {
    switch (error) {
    case vfs_error::invalid_path:
        return VirtualEmiErrorCode::invalid_path;
    case vfs_error::ambiguous:
        return VirtualEmiErrorCode::ambiguous_overlay;
    case vfs_error::too_large:
        return VirtualEmiErrorCode::oversize_overlay;
    case vfs_error::not_found:
    case vfs_error::out_of_range:
    case vfs_error::denied:
    case vfs_error::corrupt:
    case vfs_error::io:
    case vfs_error::unsynced:
        return VirtualEmiErrorCode::io_failed;
    }
    return VirtualEmiErrorCode::io_failed;
}

[[nodiscard]] bool parse_slot_name(std::string_view name, std::size_t& out_slot) noexcept {
    constexpr std::string_view suffix = ".bin";
    if (!name.ends_with(suffix)) return false;
    const auto digits = name.substr(0, name.size() - suffix.size());
    if (digits.empty()) return false;

    std::size_t value = 0;
    for (const char ch : digits) {
        if (ch < '0' || ch > '9') return false;
        const auto digit = static_cast<std::size_t>(ch - '0');
        if (value > (std::numeric_limits<std::size_t>::max() - digit) / 10) return false;
        value = value * 10 + digit;
    }
    out_slot = value;
    return true;
}

struct PendingOverlay {
    std::size_t slot = 0;
    std::vector<std::byte> payload;
};

} // namespace

std::expected<EmiArchive, VirtualEmiError> resolve_virtual_emi(EmiArchive base, const foundation::io::vfs& files,
                                                               std::string_view archive_path,
                                                               const EmiSlotClassifier& classify,
                                                               VirtualEmiOptions options) {
    if (!classify) {
        return fail(VirtualEmiErrorCode::invalid_argument, "missing EMI slot classifier");
    }

    const auto normalized = foundation::io::normalize_path(archive_path);
    if (!normalized) {
        return fail(VirtualEmiErrorCode::invalid_path, "invalid EMI archive path '" + std::string(archive_path) + "'");
    }

    std::string directory = "emi/";
    directory += *normalized;

    const auto listed = files.list(directory);
    if (!listed) {
        if (listed.error() == vfs_error::not_found) return base;
        return fail(map_vfs_error(listed.error()), "cannot list EMI overlay directory '" + directory +
                                                       "': " + std::string(vfs_error_name(listed.error())));
    }

    std::vector<bool> seen(base.entries.size(), false);
    std::vector<PendingOverlay> pending;
    pending.reserve(listed->size());
    std::uint64_t total_bytes = 0;

    for (const auto& child : *listed) {
        const std::string path = directory + '/' + child.name;
        if (child.directory) {
            return fail(VirtualEmiErrorCode::invalid_overlay, "EMI overlay entry must be a file: '" + path + "'");
        }

        std::size_t slot = 0;
        if (!parse_slot_name(child.name, slot)) {
            return fail(VirtualEmiErrorCode::invalid_overlay, "EMI overlay must be named <slot>.bin: '" + path + "'");
        }
        if (slot >= base.entries.size()) {
            return fail(VirtualEmiErrorCode::invalid_overlay,
                        "EMI overlay slot " + std::to_string(slot) + " is out of range for '" + *normalized + "'");
        }
        if (seen[slot]) {
            return fail(VirtualEmiErrorCode::ambiguous_overlay,
                        "multiple EMI overlay files target slot " + std::to_string(slot) + " of '" + *normalized + "'");
        }
        seen[slot] = true;

        const EmiSlotKind kind = classify(slot, base.entries[slot]);
        if (kind == EmiSlotKind::OpaqueCode) {
            return fail(VirtualEmiErrorCode::not_replaceable,
                        "EMI slot " + std::to_string(slot) + " of '" + *normalized +
                            "' is opaque code and cannot be replaced from a data mount");
        }
        if (kind != EmiSlotKind::Table && kind != EmiSlotKind::Data) {
            return fail(VirtualEmiErrorCode::invalid_argument,
                        "EMI slot classifier returned an unknown kind for slot " + std::to_string(slot));
        }

        auto source = files.open(path);
        if (!source) {
            return fail(map_vfs_error(source.error()),
                        "cannot open EMI overlay '" + path + "': " + std::string(vfs_error_name(source.error())));
        }

        const std::uint64_t size = (*source)->size();
        if (size > std::numeric_limits<std::uint32_t>::max()) {
            return fail(VirtualEmiErrorCode::oversize_overlay,
                        "EMI overlay '" + path + "' exceeds the 32-bit EMI entry size");
        }
        if (size > options.max_overlay_bytes) {
            return fail(VirtualEmiErrorCode::oversize_overlay,
                        "EMI overlay '" + path + "' exceeds the per-slot size limit");
        }
        if (total_bytes > options.max_total_overlay_bytes || size > options.max_total_overlay_bytes - total_bytes) {
            return fail(VirtualEmiErrorCode::oversize_overlay,
                        "EMI overlays for '" + *normalized + "' exceed the total size limit");
        }
        total_bytes += size;

        PendingOverlay overlay;
        overlay.slot = slot;
        overlay.payload.resize(static_cast<std::size_t>(size));
        if (!overlay.payload.empty()) {
            const auto read = foundation::io::read_exact(**source, 0, overlay.payload);
            if (!read) {
                return fail(VirtualEmiErrorCode::io_failed, "cannot read EMI overlay '" + path + "'");
            }
        }
        pending.push_back(std::move(overlay));
    }

    for (auto& overlay : pending) {
        content::retail::replace_emi_payload(base, overlay.slot, overlay.payload);
    }
    return base;
}

} // namespace bof3::legacy
