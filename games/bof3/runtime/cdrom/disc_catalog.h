#pragma once

#include <engine/core/scalars.hpp>

#include <cstdint>
#include <span>
#include <string_view>

namespace psx {

class IDiscSource;

struct DiscCatalogEntry {
    std::string_view path;
    u32 lba;
    u32 size;
    std::string_view sha1;
    bool raw_xa;
};

struct DiscCatalog {
    std::string_view serial;
    std::span<const DiscCatalogEntry> files;
};

// Checked replacements for disc data also compiled into native overlays.
// Each byte view lives as long as its mounted archive.
struct NativeAsset {
    u32 key = 0;
    std::span<const u8> bytes{};
};

} // namespace psx
