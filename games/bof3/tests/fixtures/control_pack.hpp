#pragma once

#include <engine/sim/mod_profile.hpp>

#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace fixtures::control {
using engine::sim::ModSetting;
using engine::sim::ModStateSnapshot;

inline void write_text(const std::filesystem::path& path, std::string_view text) {
    std::filesystem::create_directories(path.parent_path());
    std::ofstream file(path, std::ios::binary);
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
}

inline std::string manifest(std::string_view id, std::string_view extra = {}) {
    std::string text = "[pack]\nid = \"" + std::string(id) +
                       "\"\nversion = \"1.0.0\"\n"
                       "requires_sdk = \"1.0.0\"\ntype = \"mod\"\n";
    text += extra;
    return text;
}

inline std::filesystem::path control_pack(const std::filesystem::path& root, std::string_view id,
                                          std::string_view control, std::string_view extra = {}) {
    const auto directory = root / std::string(id);
    write_text(directory / "pack.toml", manifest(id, extra));
    write_text(directory / "scripts/control.luau", control);
    return directory;
}

inline std::span<const std::byte> bytes_of(std::string_view text) {
    return std::as_bytes(std::span{text});
}

inline std::string saved_text(const ModStateSnapshot& snapshot, std::string_view mod_id) {
    const auto blob = snapshot.saves.get(mod_id);
    if (!blob) return {};
    return {reinterpret_cast<const char*>(blob->data()), blob->size()};
}

inline const ModSetting* find_setting(const std::vector<ModSetting>& settings, std::string_view mod_id,
                                      std::string_view id) {
    for (const ModSetting& setting : settings) {
        if (setting.mod_id == mod_id && setting.id == id) return &setting;
    }
    return nullptr;
}

} // namespace fixtures::control
