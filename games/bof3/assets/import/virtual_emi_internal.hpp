#pragma once

#include <bof3/assets/formats/registry.hpp>
#include <bof3/assets/import/virtual_emi.hpp>
#include <engine/core/vfs/source.hpp>

#include "field_placement.hpp"

#include <cstddef>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bof3::assets::import::emi_internal {

using bof3::assets::formats::EmiArchive;
using io::VfsError;
using Payload = std::vector<std::byte>;

struct FieldArchive {
    u32 area{};
    u8 width{};
    u8 height{};
    FieldArchiveEntries entries{};
    const bof3::assets::formats::EmiEntry* animation = nullptr;
};

[[nodiscard]] inline std::unexpected<VirtualEmiError> Fail(VirtualEmiErrorCode code, std::string message) {
    return std::unexpected(VirtualEmiError{code, std::move(message)});
}

VirtualEmiErrorCode MapVfsError(io::VfsError error);
bool AreaAnimation(const bof3::assets::formats::EmiEntry& entry) noexcept;
void ValidatePayload(const bof3::assets::formats::Format& format, const bof3::assets::formats::EmiEntry& entry,
                     std::span<const std::byte> bytes, EmiLayout layout);
FieldArchive InspectField(const EmiArchive& archive, std::string_view path);
std::expected<Payload, VirtualEmiError> ReadOverlay(const io::Vfs& files, const std::string& path,
                                                    const VirtualEmiOptions& options, u64 total_bytes,
                                                    usize original_size, bool same_size);
std::expected<void, VirtualEmiError> RebuildSetup(const FieldArchive& field, const VirtualEmiOptions& options,
                                                  Payload& candidate, const std::string& path);

} // namespace bof3::assets::import::emi_internal
