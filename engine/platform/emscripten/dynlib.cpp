#include <engine/platform/dynlib.hpp>

#include <cstdlib>
#include <filesystem>

namespace platform::os {

using core::cstr;
using core::Expected;
using core::Str;
using core::StrView;

ModulePlatform HostModulePlatform() noexcept {
    return ModulePlatform::Linux;
}

Expected<Str, Str> CreatePrivateTempDir(StrView prefix) {
    if (prefix.contains('/') || prefix.contains("..") || prefix.contains('\0') || prefix == ".") {
        return std::unexpected(Str("invalid temp directory prefix"));
    }
    std::error_code ec;
    const std::filesystem::path base = std::filesystem::temp_directory_path(ec);
    if (ec) {
        return std::unexpected(Str("failed to locate temp directory: ") + ec.message());
    }
    const Str safe_prefix = prefix.empty() ? Str("engine_tmp_") : Str(prefix);
    Str tmpl = (base / (safe_prefix + "XXXXXX")).string();
    char* created = ::mkdtemp(tmpl.data());
    if (created == nullptr) {
        return std::unexpected(Str("mkdtemp failed"));
    }
    return Str(created);
}

bool DynLib::Open(StrView /*path*/) noexcept {
    Close();
    return false;
}

void DynLib::Close() noexcept {
    m_handle = nullptr;
}

void* DynLib::Symbol(cstr /*name*/) const noexcept {
    return nullptr;
}

bool DynLib::IsModuleMapped(StrView /*path_substring*/) noexcept {
    return false;
}

} // namespace platform::os
