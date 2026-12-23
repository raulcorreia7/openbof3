#include <engine/base/paths/utf8.hpp>
#include <engine/base/platform/files.hpp>
#include <engine/client/shader_library.hpp>

#include "embedded_shaders.hpp"

#include <algorithm>
#include <filesystem>
#include <stdexcept>
#include <vector>

namespace client {

namespace {

namespace fs = std::filesystem;

using core::byte;

constexpr StrView kVfsShaderPrefix = "shaders/";

[[nodiscard]] bool TryReadDevOverride(const ShaderResolveRequest& request, ShaderResolveResult& out, Str* error_out) {
    if (request.dev_override_dir.empty()) return false;
    const fs::path candidate = core::PathFromUtf8(request.dev_override_dir) / request.key;
    std::error_code ec;
    if (!fs::exists(candidate, ec) || ec || !fs::is_regular_file(candidate, ec) || ec) return false;
    try {
        out.source = platform::ReadFile(candidate, kMaxShaderOverrideBytes);
        out.path = core::PathToUtf8(candidate);
        out.overridden = true;
        return true;
    } catch (const std::exception& e) {
        if (error_out != nullptr) {
            *error_out = Str("shader override read failed for ") + Str(request.key) + ": " + e.what();
        }
        return false;
    }
}

[[nodiscard]] bool TryReadVfsOverride(const ShaderResolveRequest& request, ShaderResolveResult& out) {
    if (request.vfs == nullptr) return false;
    const Str vfs_path = Str(kVfsShaderPrefix) + Str(request.key);
    const auto opened = request.vfs->Open(vfs_path);
    if (!opened) return false;
    const u64 file_size = (*opened)->size();
    if (file_size > static_cast<u64>(kMaxShaderOverrideBytes)) return false;

    std::vector<byte> buffer(static_cast<usize>(file_size));
    const auto read_count = (*opened)->ReadAt(0u, buffer);
    if (!read_count || *read_count != buffer.size()) return false;

    out.source.assign(reinterpret_cast<const char*>(buffer.data()), buffer.size());
    out.path = vfs_path;
    out.overridden = true;
    return true;
}

} // namespace

Opt<StrView> FindEmbeddedShader(StrView key) noexcept {
    const auto& all = embedded_shaders::kAllShaders;
    const auto* const it = std::ranges::find_if(all, [key](const auto& entry) { return entry.key == key; });
    if (it == all.end()) return std::nullopt;
    return it->source;
}

usize EmbeddedShaderCount() noexcept {
    return embedded_shaders::kAllShaders.size();
}

bool ResolveShaderSource(const ShaderResolveRequest& request, ShaderResolveResult& out, Str* error_out) {
    out.path = Str(request.key);
    out.source.assign(request.fallback_source.data(), request.fallback_source.size());
    out.overridden = false;

    Str dev_error;
    if (TryReadDevOverride(request, out, &dev_error)) return true;
    if (!dev_error.empty()) {
        if (error_out != nullptr) *error_out = std::move(dev_error);
        return false;
    }
    if (TryReadVfsOverride(request, out)) return true;
    return true;
}

} // namespace client
