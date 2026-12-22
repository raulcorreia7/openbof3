#include <bof3/content/retail/actors.hpp>
#include <bof3/content/retail/addresses.hpp>
#include <bof3/content/retail/area.hpp>
#include <bof3/content/retail/resources.hpp>

#include "field_map_patch.hpp"
#include "virtual_emi_internal.hpp"

#include <algorithm>
#include <exception>
#include <limits>
#include <stdexcept>

namespace bof3::importer::emi_internal {
namespace {

constexpr core::u16 kMinSceneTexPage = 7u;
constexpr core::u16 kMaxSceneTexPage = 13u;
constexpr core::u8 kSceneTexVAlign = 8u;
constexpr core::u8 kMinSceneTexMode = 1u;
constexpr core::u8 kMaxSceneTexMode = 4u;

// A same-size replacement can still remove a message addressed by the live script.
void check_slots(const bof3::retail::MessageTable& before, const bof3::retail::MessageTable& after) {
    for (usize i = 0; i < before.slots.size(); ++i) {
        if (before.slots[i] && (i >= after.slots.size() || !after.slots[i])) {
            throw std::invalid_argument("missing original message slot " + std::to_string(i));
        }
    }
}

bool same_actor_texture(const bof3::retail::ActorDefinition& a, const bof3::retail::ActorDefinition& b) noexcept {
    return a.clut_select == b.clut_select && a.texture_page == b.texture_page && a.texture_v == b.texture_v &&
           a.texture_mode == b.texture_mode;
}

bool is_valid_actor_texture(const bof3::retail::ActorTable& before, const bof3::retail::ActorDefinition& b) noexcept {
    const bool valid_page =
        b.texture_page >= kMinSceneTexPage && b.texture_page <= kMaxSceneTexPage && (b.texture_page % 2u) != 0u;
    const bool valid_v = (b.texture_v % kSceneTexVAlign) == 0u;
    const bool valid_mode = b.texture_mode >= kMinSceneTexMode && b.texture_mode <= kMaxSceneTexMode;
    return valid_page && valid_v && valid_mode &&
           std::ranges::contains(before.actors, b.clut_select, &bof3::retail::ActorDefinition::clut_select);
}

void check_scene_links(std::span<const std::byte> original, std::span<const std::byte> candidate) {
    const auto before = bof3::retail::parse_actors(original);
    const auto after = bof3::retail::parse_actors(candidate);
    if (before.actors.size() != after.actors.size()) throw std::invalid_argument("changed actor count");
    for (usize i = 0; i < before.actors.size(); ++i) {
        const auto& a = before.actors[i];
        const auto& b = after.actors[i];
        if (a.id != b.id || a.script_section != b.script_section) {
            throw std::invalid_argument("changed scene id or script section");
        }
        if (!same_actor_texture(a, b) && !is_valid_actor_texture(before, b)) {
            throw std::invalid_argument("invalid scene texture or palette");
        }
    }
}

} // namespace

VirtualEmiErrorCode map_vfs_error(vfs_error error) {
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

bool area_animation(const bof3::retail::EmiEntry& entry) noexcept {
    return entry.file_type == 0u && entry.ram_ptr == bof3::retail::usa_addresses.area_script;
}

void validate_payload(const bof3::retail::Format& format, const bof3::retail::EmiEntry& entry,
                      std::span<const std::byte> bytes, EmiLayout layout) {
    using namespace bof3::retail;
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
        if (before.layout().width != after.layout().width || before.layout().height != after.layout().height) {
            throw std::invalid_argument("area map dimensions changed");
        }
    } else {
        format.validate({bytes, entry.file_type, entry.ram_ptr});
    }
}

FieldArchive inspect_field(const EmiArchive& archive, std::string_view path) {
    FieldArchive field;
    if (!canonical_field_area(path, field.area)) return {};
    const auto first = std::ranges::find_if(archive.entries, area_animation);
    if (first != archive.entries.end() && std::none_of(first + 1, archive.entries.end(), area_animation)) {
        field.animation = &*first;
    }

    FieldArchiveEntries entries{};
    if (!canonical_field_entries(archive, field.area, entries)) return field;
    try {
        const auto map = bof3::retail::parse_area(entries.map->payload);
        field.width = map.layout().width;
        field.height = map.layout().height;
        if (field.width && field.height) field.entries = entries;
    } catch (const std::exception&) {
        // Grid and placement edits require a map. The animation table is independent.
        return field;
    }
    return field;
}

std::expected<Payload, VirtualEmiError> read_overlay(const io::vfs& files, const std::string& path,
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
    if (!bytes.empty() && !io::read_exact(**source, 0u, bytes)) {
        return fail(VirtualEmiErrorCode::io_failed, "cannot read EMI overlay '" + path + "'");
    }
    return bytes;
}

std::expected<void, VirtualEmiError> rebuild_setup(const FieldArchive& field, const VirtualEmiOptions& options,
                                                   Payload& candidate, const std::string& path) {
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

} // namespace bof3::importer::emi_internal
