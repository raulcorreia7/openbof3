#include <engine/base/io/path.hpp>

#include "field_animation.hpp"
#include "field_grid.hpp"
#include "virtual_emi_internal.hpp"

#include <charconv>
#include <exception>

namespace bof3::importer {
namespace {

using emi_internal::area_animation;
using emi_internal::EmiArchive;
using emi_internal::fail;
using emi_internal::FieldArchive;
using emi_internal::inspect_field;
using emi_internal::map_vfs_error;
using emi_internal::Payload;
using emi_internal::read_overlay;
using emi_internal::rebuild_setup;
using emi_internal::validate_payload;
using io::vfs_error;

[[nodiscard]] bool parse_slot_name(std::string_view name, usize& out_slot) noexcept {
    constexpr std::string_view kSuffix = ".bin";
    if (!name.ends_with(kSuffix)) return false;
    const auto digits = name.substr(0u, name.size() - kSuffix.size());
    if (digits.empty()) return false;

    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), out_slot);
    return error == std::errc{} && end == digits.data() + digits.size();
}

struct PendingOverlay {
    usize slot = 0;
    Payload payload;
};

struct OverlayPolicy {
    const EmiSlotClassifier* custom;
    const VirtualEmiOptions& options;
    const FieldArchive& field;

    [[nodiscard]] std::expected<void, VirtualEmiError> check_allowed(const std::string& path, usize slot,
                                                                     const bof3::retail::EmiEntry& original,
                                                                     EmiSlotKind kind, bool setup, bool grid,
                                                                     bool animation) const {
        if (!custom && area_animation(original) && !animation) {
            return fail(VirtualEmiErrorCode::invalid_overlay,
                        "EMI area animation overlay '" + path + "' has a noncanonical path or duplicate script slot");
        }
        if (kind == EmiSlotKind::OpaqueCode && !setup && !grid) {
            return fail(VirtualEmiErrorCode::not_replaceable, "EMI overlay '" + path + "' targets opaque code");
        }
        if (!setup && !grid && kind != EmiSlotKind::Table && kind != EmiSlotKind::Data) {
            return fail(VirtualEmiErrorCode::invalid_argument,
                        "EMI slot classifier returned an unknown kind for slot " + std::to_string(slot));
        }
        return {};
    }

    [[nodiscard]] std::expected<void, VirtualEmiError>
    check_content(const std::string& path, const bof3::retail::EmiEntry& original, const bof3::retail::Format* format,
                  const Payload& bytes, bool grid, bool animation) const {
        if (animation) {
            if (!valid_field_animation(original.payload, bytes)) {
                return fail(VirtualEmiErrorCode::invalid_overlay,
                            "EMI area animation overlay '" + path + "' exceeds the show-step mutation limits");
            }
        } else if (format) {
            try {
                validate_payload(*format, original, bytes, options.layout);
            } catch (const std::exception& error) {
                return fail(VirtualEmiErrorCode::invalid_overlay,
                            "EMI overlay '" + path + "' failed validation: " + error.what());
            }
        }
        if ((grid || (format && format->id == "area-cells")) &&
            (!grid || !valid_field_grid(original.payload, bytes, field.width, field.height))) {
            return fail(VirtualEmiErrorCode::invalid_overlay,
                        "EMI area-cells overlay '" + path + "' changes the field grid tail or padding");
        }
        return {};
    }

    [[nodiscard]] std::expected<Payload, VirtualEmiError> resolve(const io::vfs& files, const std::string& path,
                                                                  usize slot, const bof3::retail::EmiEntry& original,
                                                                  u64 total_bytes) const {
        const auto [kind, format] =
            custom ? EmiSlotClassification{(*custom)(slot, original)} : classify_emi_slot(original);
        const bool setup = field.entries.module == &original;
        const bool animation = field.animation == &original;
        // The general format classifier labels a completely empty grid as reserved.
        const bool grid = field.entries.cells == &original && original.payload.size() == kFieldGridBytes;
        if (auto allowed = check_allowed(path, slot, original, kind, setup, grid, animation); !allowed) {
            return std::unexpected(std::move(allowed.error()));
        }
        auto bytes = read_overlay(files, path, options, total_bytes, original.payload.size(), setup || animation);
        if (!bytes) return bytes;
        if (setup) {
            if (auto result = rebuild_setup(field, options, *bytes, path); !result) {
                return std::unexpected(std::move(result.error()));
            }
            return bytes;
        }
        if (auto ok = check_content(path, original, format, *bytes, grid, animation); !ok) {
            return std::unexpected(std::move(ok.error()));
        }
        return bytes;
    }
};

[[nodiscard]] std::expected<VirtualEmiResolution, VirtualEmiError> compose(EmiArchive base, const io::vfs& files,
                                                                           std::string_view archive_path,
                                                                           const EmiSlotClassifier* custom,
                                                                           const VirtualEmiOptions& options) {
    const auto normalized = io::normalize_path(archive_path);
    if (!normalized) {
        return fail(VirtualEmiErrorCode::invalid_path, "invalid EMI archive path '" + std::string(archive_path) + "'");
    }

    std::string directory = "emi/";
    directory += *normalized;

    const auto listed = files.list(directory);
    if (!listed) {
        if (listed.error() == vfs_error::not_found) return VirtualEmiResolution{std::move(base)};
        return fail(map_vfs_error(listed.error()), "cannot list EMI overlay directory '" + directory +
                                                       "': " + std::string(vfs_error_name(listed.error())));
    }

    std::vector<bool> seen(base.entries.size(), false);
    std::vector<PendingOverlay> pending;
    pending.reserve(listed->size());
    u64 total_bytes = 0;
    const auto field = custom ? FieldArchive{} : inspect_field(base, *normalized);
    const OverlayPolicy policy{custom, options, field};

    for (const auto& child : *listed) {
        const std::string path = directory + '/' + child.name;
        if (child.directory) {
            return fail(VirtualEmiErrorCode::invalid_overlay, "EMI overlay entry must be a file: '" + path + "'");
        }
        usize slot = 0;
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

        auto payload = policy.resolve(files, path, slot, base.entries[slot], total_bytes);
        if (!payload) return std::unexpected(std::move(payload.error()));
        total_bytes += payload->size();
        pending.push_back({slot, std::move(*payload)});
    }

    for (auto& overlay : pending) {
        bof3::retail::replace_emi_payload(base, overlay.slot, overlay.payload);
    }
    return VirtualEmiResolution{std::move(base), total_bytes};
}

} // namespace

EmiSlotClassification classify_emi_slot(const bof3::retail::EmiEntry& entry) {
    const auto* format = bof3::retail::classify_entry({entry.payload, entry.file_type, entry.ram_ptr});
    if (!format || format->id == "code" || format->id == "area-aux" || format->id == "reserve") return {};
    return {format->family.ends_with("table") ? EmiSlotKind::Table : EmiSlotKind::Data, format};
}

std::expected<EmiArchive, VirtualEmiError> resolve_virtual_emi(EmiArchive base, const io::vfs& files,
                                                               std::string_view archive_path,
                                                               const EmiSlotClassifier& classify,
                                                               const VirtualEmiOptions& options) {
    if (!classify) return fail(VirtualEmiErrorCode::invalid_argument, "missing EMI slot classifier");
    auto result = compose(std::move(base), files, archive_path, &classify, options);
    if (!result) return std::unexpected(std::move(result.error()));
    return std::move(result->archive);
}

std::expected<VirtualEmiResolution, VirtualEmiError> resolve_policy_virtual_emi(EmiArchive base, const io::vfs& files,
                                                                                std::string_view archive_path,
                                                                                const VirtualEmiOptions& options) {
    return compose(std::move(base), files, archive_path, nullptr, options);
}

} // namespace bof3::importer
