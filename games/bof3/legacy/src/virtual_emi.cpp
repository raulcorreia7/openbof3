#include <bof3/legacy/virtual_emi.hpp>
#include <content/retail/actors.hpp>
#include <content/retail/addresses.hpp>
#include <content/retail/area.hpp>
#include <content/retail/registry.hpp>
#include <content/retail/resources.hpp>
#include <foundation/io/path.hpp>
#include <foundation/io/source.hpp>

#include "field_animation.hpp"
#include "field_grid.hpp"
#include "field_map_patch.hpp"
#include "field_placement.hpp"

#include <algorithm>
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

[[nodiscard]] bool parse_slot_name(std::string_view name, usize& out_slot) noexcept {
    constexpr std::string_view suffix = ".bin";
    if (!name.ends_with(suffix)) return false;
    const auto digits = name.substr(0, name.size() - suffix.size());
    if (digits.empty()) return false;

    const auto [end, error] = std::from_chars(digits.data(), digits.data() + digits.size(), out_slot);
    return error == std::errc{} && end == digits.data() + digits.size();
}

struct PendingOverlay {
    usize slot = 0;
    std::vector<std::byte> payload;
};

// A same-size replacement can still remove a message addressed by the live script.
void check_slots(const content::retail::MessageTable& before, const content::retail::MessageTable& after) {
    for (usize i = 0; i < before.slots.size(); ++i) {
        if (before.slots[i] && (i >= after.slots.size() || !after.slots[i]))
            throw std::invalid_argument("missing original message slot " + std::to_string(i));
    }
}

void check_scene_links(std::span<const std::byte> original, std::span<const std::byte> candidate) {
    const auto before = content::retail::parse_actors(original);
    const auto after = content::retail::parse_actors(candidate);
    if (before.actors.size() != after.actors.size()) throw std::invalid_argument("changed actor count");
    for (usize i = 0; i < before.actors.size(); ++i) {
        const auto& a = before.actors[i];
        const auto& b = after.actors[i];
        if (a.id != b.id || a.script_section != b.script_section) {
            throw std::invalid_argument("changed scene id or script section");
        }
        if (a.clut_select == b.clut_select && a.texture_page == b.texture_page && a.texture_v == b.texture_v &&
            a.texture_mode == b.texture_mode)
            continue;
        if (b.texture_page < 7 || b.texture_page > 13 || b.texture_page % 2 == 0 || b.texture_v % 8 != 0 ||
            b.texture_mode < 1 || b.texture_mode > 4 ||
            !std::ranges::contains(before.actors, b.clut_select, &content::retail::ActorDefinition::clut_select)) {
            throw std::invalid_argument("invalid scene texture or palette");
        }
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
    } else if (layout == EmiLayout::Fixed && format.id == "area-actors") {
        check_scene_links(entry.payload, bytes);
    } else if (format.id == "area-map" && layout == EmiLayout::Fixed) {
        if (!valid_field_map(entry.payload, bytes)) throw std::invalid_argument("invalid area map change");
    } else if (format.id == "area-map") {
        const auto before = parse_area(entry.payload);
        const auto after = parse_area(bytes);
        if (before.layout().width != after.layout().width || before.layout().height != after.layout().height)
            throw std::invalid_argument("area map dimensions changed");
    } else {
        format.validate({bytes, entry.file_type, entry.ram_ptr});
    }
}

struct FieldArchive {
    u32 area{};
    u8 width{};
    u8 height{};
    FieldArchiveEntries entries{};
    const content::retail::EmiEntry* animation = nullptr;
};

bool area_animation(const content::retail::EmiEntry& entry) noexcept {
    return entry.file_type == 0 && entry.ram_ptr == content::retail::usa_addresses.area_script;
}

[[nodiscard]] FieldArchive inspect_field(const EmiArchive& archive, std::string_view path) {
    FieldArchive field;
    if (!canonical_field_area(path, field.area)) return {};
    const auto first = std::ranges::find_if(archive.entries, area_animation);
    if (first != archive.entries.end() && std::none_of(first + 1, archive.entries.end(), area_animation))
        field.animation = &*first;

    FieldArchiveEntries entries{};
    if (!canonical_field_entries(archive, field.area, entries)) return field;
    try {
        const auto map = content::retail::parse_area(entries.map->payload);
        field.width = map.layout().width;
        field.height = map.layout().height;
        if (field.width && field.height) field.entries = entries;
    } catch (const std::exception&) {
        // Grid and placement edits require a map. The animation table is independent.
        return field;
    }
    return field;
}

using Payload = std::vector<std::byte>;

[[nodiscard]] std::expected<Payload, VirtualEmiError> read_overlay(const foundation::io::vfs& files,
                                                                   const std::string& path,
                                                                   const VirtualEmiOptions& options, u64 total_bytes,
                                                                   usize original_size, bool same_size) {
    const auto info = files.select_file(path);
    if (!info) {
        return fail(map_vfs_error(info.error()),
                    "cannot stat EMI overlay '" + path + "': " + std::string(vfs_error_name(info.error())));
    }
    const u64 size = info->size();
    if (size > std::numeric_limits<u32>::max()) {
        return fail(VirtualEmiErrorCode::oversize_overlay,
                    "EMI overlay '" + path + "' exceeds the 32-bit EMI entry size");
    }
    if (size > options.max_overlay_bytes) {
        return fail(VirtualEmiErrorCode::oversize_overlay,
                    "EMI overlay '" + path + "' exceeds the per-slot size limit");
    }
    if (total_bytes > options.max_total_overlay_bytes || size > options.max_total_overlay_bytes - total_bytes) {
        return fail(VirtualEmiErrorCode::oversize_overlay, "EMI overlay '" + path + "' exceeds the total size limit");
    }
    if ((options.layout == EmiLayout::Fixed || same_size) && size != original_size) {
        return fail(VirtualEmiErrorCode::invalid_overlay, "EMI overlay '" + path + "' changes payload length from " +
                                                              std::to_string(original_size) + " to " +
                                                              std::to_string(size));
    }
    auto source = info->open();
    if (!source) {
        return fail(map_vfs_error(source.error()),
                    "cannot open EMI overlay '" + path + "': " + std::string(vfs_error_name(source.error())));
    }

    Payload bytes(static_cast<usize>(size));
    if (!bytes.empty() && !foundation::io::read_exact(**source, 0, bytes)) {
        return fail(VirtualEmiErrorCode::io_failed, "cannot read EMI overlay '" + path + "'");
    }
    return bytes;
}

[[nodiscard]] std::expected<void, VirtualEmiError> rebuild_setup(const FieldArchive& field,
                                                                 const VirtualEmiOptions& options, Payload& candidate,
                                                                 const std::string& path) {
    if (!options.read_executable) {
        return fail(VirtualEmiErrorCode::not_replaceable,
                    "EMI field setup '" + path + "' requires the original executable");
    }
    const auto executable = options.read_executable();
    if (!executable) return fail(VirtualEmiErrorCode::io_failed, executable.error());

    const FieldPlacement placement{field.area, field.width, field.height, field.entries.scenes->payload, *executable};
    auto rebuilt = field.entries.module->payload;
    if (!apply_field_placement(placement, rebuilt, candidate)) {
        return fail(VirtualEmiErrorCode::invalid_overlay,
                    "EMI field setup '" + path + "' failed actor operand validation");
    }
    candidate = std::move(rebuilt);
    return {};
}

struct OverlayPolicy {
    const EmiSlotClassifier* custom;
    const VirtualEmiOptions& options;
    const FieldArchive& field;

    [[nodiscard]] std::expected<Payload, VirtualEmiError> resolve(const foundation::io::vfs& files,
                                                                  const std::string& path, usize slot,
                                                                  const content::retail::EmiEntry& original,
                                                                  u64 total_bytes) const {
        const auto [kind, format] =
            custom ? EmiSlotClassification{(*custom)(slot, original)} : classify_emi_slot(original);
        const bool setup = field.entries.module == &original;
        const bool animation = field.animation == &original;
        if (!custom && area_animation(original) && !animation) {
            return fail(VirtualEmiErrorCode::invalid_overlay,
                        "EMI area animation overlay '" + path + "' has a noncanonical path or duplicate script slot");
        }
        // The general format classifier labels a completely empty grid as reserved.
        const bool grid = field.entries.cells == &original && original.payload.size() == kFieldGridBytes;
        if (kind == EmiSlotKind::OpaqueCode && !setup && !grid) {
            return fail(VirtualEmiErrorCode::not_replaceable, "EMI overlay '" + path + "' targets opaque code");
        }
        if (!setup && !grid && kind != EmiSlotKind::Table && kind != EmiSlotKind::Data) {
            return fail(VirtualEmiErrorCode::invalid_argument,
                        "EMI slot classifier returned an unknown kind for slot " + std::to_string(slot));
        }
        auto bytes = read_overlay(files, path, options, total_bytes, original.payload.size(), setup || animation);
        if (!bytes) return bytes;
        if (setup) {
            if (auto result = rebuild_setup(field, options, *bytes, path); !result)
                return std::unexpected(std::move(result.error()));
            return bytes;
        }
        if (animation) {
            if (!valid_field_animation(original.payload, *bytes)) {
                return fail(VirtualEmiErrorCode::invalid_overlay,
                            "EMI area animation overlay '" + path + "' exceeds the show-step mutation limits");
            }
        } else if (format) {
            try {
                validate_payload(*format, original, *bytes, options.layout);
            } catch (const std::exception& error) {
                return fail(VirtualEmiErrorCode::invalid_overlay,
                            "EMI overlay '" + path + "' failed validation: " + error.what());
            }
        }
        if ((grid || (format && format->id == "area-cells")) &&
            (!grid || !valid_field_grid(original.payload, *bytes, field.width, field.height))) {
            return fail(VirtualEmiErrorCode::invalid_overlay,
                        "EMI area-cells overlay '" + path + "' changes the field grid tail or padding");
        }
        return bytes;
    }
};

[[nodiscard]] std::expected<VirtualEmiResolution, VirtualEmiError>
compose(EmiArchive base, const foundation::io::vfs& files, std::string_view archive_path,
        const EmiSlotClassifier* custom, const VirtualEmiOptions& options) {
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
                                                               const VirtualEmiOptions& options) {
    if (!classify) return fail(VirtualEmiErrorCode::invalid_argument, "missing EMI slot classifier");
    auto result = compose(std::move(base), files, archive_path, &classify, options);
    if (!result) return std::unexpected(std::move(result.error()));
    return std::move(result->archive);
}

std::expected<VirtualEmiResolution, VirtualEmiError> resolve_policy_virtual_emi(EmiArchive base,
                                                                                const foundation::io::vfs& files,
                                                                                std::string_view archive_path,
                                                                                const VirtualEmiOptions& options) {
    return compose(std::move(base), files, archive_path, nullptr, options);
}

} // namespace bof3::legacy
