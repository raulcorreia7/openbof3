#pragma once

#include <bof3/assets/import/importer_abi.h>
#include <bof3/assets/import/retail_adapter.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <algorithm>
#include <cstring>
#include <vector>

extern "C" bool engine_load_content_with_mods(const char* source, core::Span<const core::Str> paths,
                                              sim::ContentPackage* package, core::Str* error);

namespace bof3::assets::import {

void VerifyCookedPack(core::StrView zip_path);

extern "C" bool engine_cook_pack(const char* source, core::Span<const core::Str> mods, const char* output_zip,
                                 core::Str* error);

inline void WriteAbiError(char* buf, core::usize capacity, core::StrView msg) noexcept {
    if (!buf || capacity == 0u) return;
    const core::usize copy_len = std::min(msg.size(), capacity - 1u);
    if (copy_len > 0u) std::memcpy(buf, msg.data(), copy_len);
    buf[copy_len] = '\0';
}

inline std::vector<core::Str> CollectAbiModPaths(const char* const* mod_paths, core::usize mod_count) {
    std::vector<core::Str> mods;
    if (!mod_paths || mod_count == 0u) return mods;
    mods.reserve(mod_count);
    for (core::usize i = 0u; i < mod_count; ++i) {
        if (mod_paths[i]) mods.emplace_back(mod_paths[i]);
    }
    return mods;
}

} // namespace bof3::assets::import
