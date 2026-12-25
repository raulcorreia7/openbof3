#include <bof3/assets/formats/actors.hpp>
#include <bof3/assets/formats/addresses.hpp>
#include <bof3/assets/formats/area.hpp>
#include <bof3/assets/formats/resources.hpp>

#include "field_map_patch.hpp"
#include "virtual_emi_internal.hpp"

#include <algorithm>
#include <exception>
#include <limits>
#include <stdexcept>

namespace bof3::assets::import::emi_internal {
namespace {

constexpr core::u16 kMinSceneTexPage = 7u;
constexpr core::u16 kMaxSceneTexPage = 13u;
constexpr core::u8 kSceneTexVAlign = 8u;
constexpr core::u8 kMinSceneTexMode = 1u;
constexpr core::u8 kMaxSceneTexMode = 4u;

// A same-size replacement can still remove a message addressed by the live script.
void CheckSlots(const bof3::assets::formats::MessageTable& before, const bof3::assets::formats::MessageTable& after) {
    for (usize i = 0; i < before.slots.size(); ++i) {
        if (before.slots[i] && (i >= after.slots.size() || !after.slots[i])) {
            throw std::invalid_argument("missing original message slot " + std::to_string(i));
        }
    }
}

bool SameActorTexture(const bof3::assets::formats::ActorDefinition& a,
                      const bof3::assets::formats::ActorDefinition& b) noexcept {
    return a.clut_select == b.clut_select && a.texture_page == b.texture_page && a.texture_v == b.texture_v &&
           a.texture_mode == b.texture_mode;
}

bool IsValidActorTexture(const bof3::assets::formats::ActorTable& before,
                         const bof3::assets::formats::ActorDefinition& b) noexcept {
    const bool valid_page =
        b.texture_page >= kMinSceneTexPage && b.texture_page <= kMaxSceneTexPage && (b.texture_page % 2u) != 0u;
    const bool valid_v = (b.texture_v % kSceneTexVAlign) == 0u;
    const bool valid_mode = b.texture_mode >= kMinSceneTexMode && b.texture_mode <= kMaxSceneTexMode;
    return valid_page && valid_v && valid_mode &&
           std::ranges::contains(before.actors, b.clut_select, &bof3::assets::formats::ActorDefinition::clut_select);
}

void CheckSceneLinks(std::span<const std::byte> original, std::span<const std::byte> candidate) {
    const auto before = bof3::assets::formats::ParseActors(original);
    const auto after = bof3::assets::formats::ParseActors(candidate);
    if (before.actors.size() != after.actors.size()) throw std::invalid_argument("changed actor count");
    for (usize i = 0; i < before.actors.size(); ++i) {
        const auto& a = before.actors[i];
        const auto& b = after.actors[i];
        if (a.id != b.id || a.script_section != b.script_section) {
            throw std::invalid_argument("changed scene id or script section");
        }
        if (!SameActorTexture(a, b) && !IsValidActorTexture(before, b)) {
            throw std::invalid_argument("invalid scene texture or palette");
        }
    }
}

} // namespace

VirtualEmiErrorCode MapVfsError(VfsError error) {
    switch (error) {
    case VfsError::InvalidPath:
        return VirtualEmiErrorCode::InvalidPath;
    case VfsError::Ambiguous:
        return VirtualEmiErrorCode::AmbiguousOverlay;
    case VfsError::TooLarge:
        return VirtualEmiErrorCode::OversizeOverlay;
    case VfsError::NotFound:
    case VfsError::OutOfRange:
    case VfsError::Denied:
    case VfsError::Corrupt:
    case VfsError::Io:
    case VfsError::Unsynced:
        return VirtualEmiErrorCode::IoFailed;
    }
    return VirtualEmiErrorCode::IoFailed;
}

bool AreaAnimation(const bof3::assets::formats::EmiEntry& entry) noexcept {
    return entry.file_type == 0u && entry.ram_ptr == bof3::assets::formats::kUsaAddresses.area_script;
}

void ValidatePayload(const bof3::assets::formats::Format& format, const bof3::assets::formats::EmiEntry& entry,
                     std::span<const std::byte> bytes, EmiLayout layout) {
    using namespace bof3::assets::formats;
    if (layout == EmiLayout::Fixed && format.id == "area-message") {
        CheckSlots(ParseMessages(entry.payload), ParseMessages(bytes));
    } else if (layout == EmiLayout::Fixed && format.id == "resources") {
        const auto before = ParseResources(entry.payload);
        const auto after = ParseResources(bytes);
        CheckSlots(before.first, after.first);
        CheckSlots(before.second, after.second);
    } else if (layout == EmiLayout::Fixed && format.id == "area-actors") {
        CheckSceneLinks(entry.payload, bytes);
    } else if (format.id == "area-map" && layout == EmiLayout::Fixed) {
        if (!ValidFieldMap(entry.payload, bytes)) throw std::invalid_argument("invalid area map change");
    } else if (format.id == "area-map") {
        const auto before = ParseArea(entry.payload);
        const auto after = ParseArea(bytes);
        if (before.Layout().width != after.Layout().width || before.Layout().height != after.Layout().height) {
            throw std::invalid_argument("area map dimensions changed");
        }
    } else {
        format.Validate({bytes, entry.file_type, entry.ram_ptr});
    }
}

FieldArchive InspectField(const EmiArchive& archive, std::string_view path) {
    FieldArchive field;
    if (!CanonicalFieldArea(path, field.area)) return {};
    const auto first = std::ranges::find_if(archive.entries, AreaAnimation);
    if (first != archive.entries.end() && std::none_of(first + 1, archive.entries.end(), AreaAnimation)) {
        field.animation = &*first;
    }

    FieldArchiveEntries entries{};
    if (!CanonicalFieldEntries(archive, field.area, entries)) return field;
    try {
        const auto map = bof3::assets::formats::ParseArea(entries.map->payload);
        field.width = map.Layout().width;
        field.height = map.Layout().height;
        if (field.width && field.height) field.entries = entries;
    } catch (const std::exception&) {
        // Grid and placement edits require a map. The animation table is independent.
        return field;
    }
    return field;
}

std::expected<Payload, VirtualEmiError> ReadOverlay(const io::Vfs& files, const std::string& path,
                                                    const VirtualEmiOptions& options, u64 total_bytes,
                                                    usize original_size, bool same_size) {
    const auto info = files.SelectFile(path);
    if (!info) {
        return Fail(MapVfsError(info.error()),
                    "cannot stat EMI overlay '" + path + "': " + std::string(VfsErrorName(info.error())));
    }
    const u64 size = info->size();
    if (size > std::numeric_limits<u32>::max()) {
        return Fail(VirtualEmiErrorCode::OversizeOverlay,
                    "EMI overlay '" + path + "' exceeds the 32-bit EMI entry size");
    }
    if (size > options.max_overlay_bytes) {
        return Fail(VirtualEmiErrorCode::OversizeOverlay, "EMI overlay '" + path + "' exceeds the per-slot size limit");
    }
    if (total_bytes > options.max_total_overlay_bytes || size > options.max_total_overlay_bytes - total_bytes) {
        return Fail(VirtualEmiErrorCode::OversizeOverlay, "EMI overlay '" + path + "' exceeds the total size limit");
    }
    if ((options.layout == EmiLayout::Fixed || same_size) && size != original_size) {
        return Fail(VirtualEmiErrorCode::InvalidOverlay, "EMI overlay '" + path + "' changes payload length from " +
                                                             std::to_string(original_size) + " to " +
                                                             std::to_string(size));
    }
    auto source = info->Open();
    if (!source) {
        return Fail(MapVfsError(source.error()),
                    "cannot open EMI overlay '" + path + "': " + std::string(VfsErrorName(source.error())));
    }

    Payload bytes(static_cast<usize>(size));
    if (!bytes.empty() && !io::ReadExact(**source, 0u, bytes)) {
        return Fail(VirtualEmiErrorCode::IoFailed, "cannot read EMI overlay '" + path + "'");
    }
    return bytes;
}

std::expected<void, VirtualEmiError> RebuildSetup(const FieldArchive& field, const VirtualEmiOptions& options,
                                                  Payload& candidate, const std::string& path) {
    if (!options.read_executable) {
        return Fail(VirtualEmiErrorCode::NotReplaceable,
                    "EMI field setup '" + path + "' requires the original executable");
    }
    const auto executable = options.read_executable();
    if (!executable) return Fail(VirtualEmiErrorCode::IoFailed, executable.error());

    const FieldPlacement placement{field.area, field.width, field.height, field.entries.scenes->payload, *executable};
    auto rebuilt = field.entries.module->payload;
    if (!ApplyFieldPlacement(placement, rebuilt, candidate)) {
        return Fail(VirtualEmiErrorCode::InvalidOverlay,
                    "EMI field setup '" + path + "' failed actor operand validation");
    }
    candidate = std::move(rebuilt);
    return {};
}

} // namespace bof3::assets::import::emi_internal
