#include <bof3/legacy/virtual_emi.hpp>
#include <content/retail/registry.hpp>
#include <content/retail/resources.hpp>
#include <foundation/io/path.hpp>
#include <foundation/io/source.hpp>

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <limits>
#include <stdexcept>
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

    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), out_slot);
    return error == std::errc{} && end == digits.data() + digits.size();
}

struct PendingOverlay {
    std::size_t slot = 0;
    std::vector<std::byte> payload;
};

// A same-size replacement can still remove a message addressed by the live script.
void check_slots(const content::retail::MessageTable& before, const content::retail::MessageTable& after) {
    for (std::size_t i = 0; i < before.slots.size(); ++i) {
        if (before.slots[i] && (i >= after.slots.size() || !after.slots[i]))
            throw std::invalid_argument("missing original message slot " + std::to_string(i));
    }
}

void validate_payload(const content::retail::Format& format, const content::retail::EmiEntry& entry,
                      std::span<const std::byte> bytes, EmiLayout layout) {
    using namespace content::retail;
    if (layout == EmiLayout::Fixed && format.id == "area-message") {
        check_slots(parse_messages(entry.payload), parse_messages(bytes));
    } else if (layout == EmiLayout::Fixed && format.id == "resources") {
        const auto before = parse_resources(entry.payload);
        const auto after = parse_resources(bytes);
        check_slots(before.first, after.first);
        check_slots(before.second, after.second);
    } else {
        format.validate({bytes, entry.file_type, entry.ram_ptr});
    }
}

[[nodiscard]] std::expected<VirtualEmiResolution, VirtualEmiError>
compose(EmiArchive base, const foundation::io::vfs& files, std::string_view archive_path,
        const EmiSlotClassifier* custom, VirtualEmiOptions options) {
    const auto normalized = foundation::io::normalize_path(archive_path);
    if (!normalized) {
        return fail(VirtualEmiErrorCode::invalid_path, "invalid EMI archive path '" + std::string(archive_path) + "'");
    }

    std::string directory = "emi/";
    directory += *normalized;

    const auto listed = files.list(directory);
    if (!listed) {
        if (listed.error() == vfs_error::not_found) {
            return VirtualEmiResolution{std::move(base)};
        }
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

        const auto& original = base.entries[slot];
        const auto [kind, format] =
            custom ? EmiSlotClassification{(*custom)(slot, original)} : classify_emi_slot(original);
        if (kind == EmiSlotKind::OpaqueCode) {
            return fail(VirtualEmiErrorCode::not_replaceable,
                        "EMI slot " + std::to_string(slot) + " of '" + *normalized +
                            "' is opaque code and cannot be replaced from a data mount");
        }
        if (kind != EmiSlotKind::Table && kind != EmiSlotKind::Data) {
            return fail(VirtualEmiErrorCode::invalid_argument,
                        "EMI slot classifier returned an unknown kind for slot " + std::to_string(slot));
        }

        const auto info = files.stat(path);
        if (!info) {
            return fail(map_vfs_error(info.error()),
                        "cannot stat EMI overlay '" + path + "': " + std::string(vfs_error_name(info.error())));
        }
        if (info->directory) {
            return fail(VirtualEmiErrorCode::io_failed, "EMI overlay '" + path + "' is no longer a file");
        }

        const std::uint64_t size = info->size;
        if (size > std::numeric_limits<std::uint32_t>::max()) {
            return fail(VirtualEmiErrorCode::oversize_overlay,
                        "EMI overlay '" + path + "' exceeds the 32-bit EMI entry size");
        }
        if (size > options.max_overlay_bytes) {
            return fail(VirtualEmiErrorCode::oversize_overlay,
                        "EMI overlay '" + path + "' exceeds the per-slot size limit");
        }
        if (total_bytes > options.max_total_overlay_bytes || size > options.max_total_overlay_bytes - total_bytes) {
            return fail(VirtualEmiErrorCode::oversize_overlay, "EMI overlay '" + path + "' for slot " +
                                                                   std::to_string(slot) + " of '" + *normalized +
                                                                   "' exceeds the total size limit");
        }
        if (options.layout == EmiLayout::Fixed && size != base.entries[slot].payload.size()) {
            return fail(VirtualEmiErrorCode::invalid_overlay, "EMI overlay slot " + std::to_string(slot) + " of '" +
                                                                  *normalized + "' changes payload length from " +
                                                                  std::to_string(base.entries[slot].payload.size()) +
                                                                  " to " + std::to_string(size));
        }

        auto source = files.open(path);
        if (!source) {
            return fail(map_vfs_error(source.error()),
                        "cannot open EMI overlay '" + path + "': " + std::string(vfs_error_name(source.error())));
        }
        if ((*source)->size() != size) {
            return fail(VirtualEmiErrorCode::io_failed, "EMI overlay '" + path + "' changed size after open");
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
        if (format) {
            try {
                validate_payload(*format, original, overlay.payload, options.layout);
            } catch (const std::exception& error) {
                return fail(VirtualEmiErrorCode::invalid_overlay, "EMI slot " + std::to_string(slot) + " of '" +
                                                                      *normalized +
                                                                      "' failed validation: " + error.what());
            }
        }
        pending.push_back(std::move(overlay));
    }

    for (auto& overlay : pending) {
        content::retail::replace_emi_payload(base, overlay.slot, overlay.payload);
    }
    return VirtualEmiResolution{std::move(base), total_bytes};
}

} // namespace

EmiSlotClassification classify_emi_slot(const content::retail::EmiEntry& entry) {
    const auto* format = content::retail::classify_entry({entry.payload, entry.file_type, entry.ram_ptr});
    if (!format || format->id == "code" || format->id == "area-aux" || format->id == "reserve") return {};
    return {format->family.ends_with("table") ? EmiSlotKind::Table : EmiSlotKind::Data, format};
}

std::expected<EmiArchive, VirtualEmiError> resolve_virtual_emi(EmiArchive base, const foundation::io::vfs& files,
                                                               std::string_view archive_path,
                                                               const EmiSlotClassifier& classify,
                                                               VirtualEmiOptions options) {
    if (!classify) return fail(VirtualEmiErrorCode::invalid_argument, "missing EMI slot classifier");
    auto result = compose(std::move(base), files, archive_path, &classify, options);
    if (!result) return std::unexpected(std::move(result.error()));
    return std::move(result->archive);
}

std::expected<VirtualEmiResolution, VirtualEmiError> resolve_policy_virtual_emi(EmiArchive base,
                                                                                const foundation::io::vfs& files,
                                                                                std::string_view archive_path,
                                                                                VirtualEmiOptions options) {
    return compose(std::move(base), files, archive_path, nullptr, options);
}

} // namespace bof3::legacy
