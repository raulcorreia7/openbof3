#pragma once

#include <bof3/content/retail/registry.hpp>
#include <bof3/importer/virtual_emi.hpp>
#include <engine/base/io/source.hpp>

#include "field_placement.hpp"

#include <cstddef>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bof3::importer::emi_internal {

using bof3::retail::EmiArchive;
using io::vfs_error;
using Payload = std::vector<std::byte>;

struct FieldArchive {
    u32 area{};
    u8 width{};
    u8 height{};
    FieldArchiveEntries entries{};
    const bof3::retail::EmiEntry* animation = nullptr;
};

[[nodiscard]] inline std::unexpected<VirtualEmiError> fail(VirtualEmiErrorCode code, std::string message) {
    return std::unexpected(VirtualEmiError{code, std::move(message)});
}

VirtualEmiErrorCode map_vfs_error(vfs_error error);
bool area_animation(const bof3::retail::EmiEntry& entry) noexcept;
void validate_payload(const bof3::retail::Format& format, const bof3::retail::EmiEntry& entry,
                      std::span<const std::byte> bytes, EmiLayout layout);
FieldArchive inspect_field(const EmiArchive& archive, std::string_view path);
std::expected<Payload, VirtualEmiError> read_overlay(const io::vfs& files, const std::string& path,
                                                     const VirtualEmiOptions& options, u64 total_bytes,
                                                     usize original_size, bool same_size);
std::expected<void, VirtualEmiError> rebuild_setup(const FieldArchive& field, const VirtualEmiOptions& options,
                                                   Payload& candidate, const std::string& path);

} // namespace bof3::importer::emi_internal
