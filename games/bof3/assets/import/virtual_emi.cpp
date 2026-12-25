#include <engine/core/vfs/path.hpp>

#include "field_animation.hpp"
#include "field_grid.hpp"
#include "virtual_emi_internal.hpp"

#include <charconv>
#include <exception>

namespace bof3::assets::import {
namespace {

using emi_internal::AreaAnimation;
using emi_internal::EmiArchive;
using emi_internal::Fail;
using emi_internal::FieldArchive;
using emi_internal::InspectField;
using emi_internal::MapVfsError;
using emi_internal::Payload;
using emi_internal::ReadOverlay;
using emi_internal::RebuildSetup;
using emi_internal::ValidatePayload;
using io::VfsError;

[[nodiscard]] bool ParseSlotName(std::string_view name, usize& out_slot) noexcept {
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

    [[nodiscard]] std::expected<void, VirtualEmiError> CheckAllowed(const std::string& path, usize slot,
                                                                    const bof3::assets::formats::EmiEntry& original,
                                                                    EmiSlotKind kind, bool setup, bool grid,
                                                                    bool animation) const {
        if (!custom && AreaAnimation(original) && !animation) {
            return Fail(VirtualEmiErrorCode::InvalidOverlay,
                        "EMI area animation overlay '" + path + "' has a noncanonical path or duplicate script slot");
        }
        if (kind == EmiSlotKind::OpaqueCode && !setup && !grid) {
            return Fail(VirtualEmiErrorCode::NotReplaceable, "EMI overlay '" + path + "' targets opaque code");
        }
        if (!setup && !grid && kind != EmiSlotKind::Table && kind != EmiSlotKind::Data) {
            return Fail(VirtualEmiErrorCode::InvalidArgument,
                        "EMI slot classifier returned an unknown kind for slot " + std::to_string(slot));
        }
        return {};
    }

    [[nodiscard]] std::expected<void, VirtualEmiError>
    CheckContent(const std::string& path, const bof3::assets::formats::EmiEntry& original,
                 const bof3::assets::formats::Format* format, const Payload& bytes, bool grid, bool animation) const {
        if (animation) {
            if (!ValidFieldAnimation(original.payload, bytes)) {
                return Fail(VirtualEmiErrorCode::InvalidOverlay,
                            "EMI area animation overlay '" + path + "' exceeds the show-step mutation limits");
            }
        } else if (format) {
            try {
                ValidatePayload(*format, original, bytes, options.layout);
            } catch (const std::exception& error) {
                return Fail(VirtualEmiErrorCode::InvalidOverlay,
                            "EMI overlay '" + path + "' failed validation: " + error.what());
            }
        }
        if ((grid || (format && format->id == "area-cells")) &&
            (!grid || !ValidFieldGrid(original.payload, bytes, field.width, field.height))) {
            return Fail(VirtualEmiErrorCode::InvalidOverlay,
                        "EMI area-cells overlay '" + path + "' changes the field grid tail or padding");
        }
        return {};
    }

    [[nodiscard]] std::expected<Payload, VirtualEmiError> Resolve(const io::Vfs& files, const std::string& path,
                                                                  usize slot,
                                                                  const bof3::assets::formats::EmiEntry& original,
                                                                  u64 total_bytes) const {
        const auto [kind, format] =
            custom ? EmiSlotClassification{(*custom)(slot, original)} : ClassifyEmiSlot(original);
        const bool setup = field.entries.module == &original;
        const bool animation = field.animation == &original;
        // The general format classifier labels a completely empty grid as reserved.
        const bool grid = field.entries.cells == &original && original.payload.size() == kFieldGridBytes;
        if (auto allowed = CheckAllowed(path, slot, original, kind, setup, grid, animation); !allowed) {
            return std::unexpected(std::move(allowed.error()));
        }
        auto bytes = ReadOverlay(files, path, options, total_bytes, original.payload.size(), setup || animation);
        if (!bytes) return bytes;
        if (setup) {
            if (auto result = RebuildSetup(field, options, *bytes, path); !result) {
                return std::unexpected(std::move(result.error()));
            }
            return bytes;
        }
        if (auto ok = CheckContent(path, original, format, *bytes, grid, animation); !ok) {
            return std::unexpected(std::move(ok.error()));
        }
        return bytes;
    }
};

[[nodiscard]] std::expected<VirtualEmiResolution, VirtualEmiError> Compose(EmiArchive base, const io::Vfs& files,
                                                                           std::string_view archive_path,
                                                                           const EmiSlotClassifier* custom,
                                                                           const VirtualEmiOptions& options) {
    const auto normalized = io::NormalizePath(archive_path);
    if (!normalized) {
        return Fail(VirtualEmiErrorCode::InvalidPath, "invalid EMI archive path '" + std::string(archive_path) + "'");
    }

    std::string directory = "emi/";
    directory += *normalized;

    const auto listed = files.List(directory);
    if (!listed) {
        if (listed.error() == VfsError::NotFound) return VirtualEmiResolution{std::move(base)};
        return Fail(MapVfsError(listed.error()), "cannot list EMI overlay directory '" + directory +
                                                     "': " + std::string(VfsErrorName(listed.error())));
    }

    std::vector<bool> seen(base.entries.size(), false);
    std::vector<PendingOverlay> pending;
    pending.reserve(listed->size());
    u64 total_bytes = 0;
    const auto field = custom ? FieldArchive{} : InspectField(base, *normalized);
    const OverlayPolicy policy{custom, options, field};

    for (const auto& child : *listed) {
        const std::string path = directory + '/' + child.name;
        if (child.directory) {
            return Fail(VirtualEmiErrorCode::InvalidOverlay, "EMI overlay entry must be a file: '" + path + "'");
        }
        usize slot = 0;
        if (!ParseSlotName(child.name, slot)) {
            return Fail(VirtualEmiErrorCode::InvalidOverlay, "EMI overlay must be named <slot>.bin: '" + path + "'");
        }
        if (slot >= base.entries.size()) {
            return Fail(VirtualEmiErrorCode::InvalidOverlay,
                        "EMI overlay slot " + std::to_string(slot) + " is out of range for '" + *normalized + "'");
        }
        if (seen[slot]) {
            return Fail(VirtualEmiErrorCode::AmbiguousOverlay,
                        "multiple EMI overlay files target slot " + std::to_string(slot) + " of '" + *normalized + "'");
        }
        seen[slot] = true;

        auto payload = policy.Resolve(files, path, slot, base.entries[slot], total_bytes);
        if (!payload) return std::unexpected(std::move(payload.error()));
        total_bytes += payload->size();
        pending.push_back({slot, std::move(*payload)});
    }

    for (auto& overlay : pending) {
        bof3::assets::formats::ReplaceEmiPayload(base, overlay.slot, overlay.payload);
    }
    return VirtualEmiResolution{std::move(base), total_bytes};
}

} // namespace

EmiSlotClassification ClassifyEmiSlot(const bof3::assets::formats::EmiEntry& entry) {
    const auto* format = bof3::assets::formats::ClassifyEntry({entry.payload, entry.file_type, entry.ram_ptr});
    if (!format || format->id == "code" || format->id == "area-aux" || format->id == "reserve") return {};
    return {format->family.ends_with("table") ? EmiSlotKind::Table : EmiSlotKind::Data, format};
}

std::expected<EmiArchive, VirtualEmiError> ResolveVirtualEmi(EmiArchive base, const io::Vfs& files,
                                                             std::string_view archive_path,
                                                             const EmiSlotClassifier& classify,
                                                             const VirtualEmiOptions& options) {
    if (!classify) return Fail(VirtualEmiErrorCode::InvalidArgument, "missing EMI slot classifier");
    auto result = Compose(std::move(base), files, archive_path, &classify, options);
    if (!result) return std::unexpected(std::move(result.error()));
    return std::move(result->archive);
}

std::expected<VirtualEmiResolution, VirtualEmiError> ResolvePolicyVirtualEmi(EmiArchive base, const io::Vfs& files,
                                                                             std::string_view archive_path,
                                                                             const VirtualEmiOptions& options) {
    return Compose(std::move(base), files, archive_path, nullptr, options);
}

} // namespace bof3::assets::import
