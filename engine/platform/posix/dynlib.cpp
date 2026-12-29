#include <engine/platform/dynlib.hpp>

#include <cstdlib>
#include <dlfcn.h>
#include <filesystem>

namespace platform::os {

using core::cstr;
using core::Expected;
using core::Str;
using core::StrView;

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
    std::filesystem::permissions(created, std::filesystem::perms::owner_all, ec);
    return Str(created);
}

bool DynLib::Open(StrView path) noexcept {
    Close();
    if (path.empty()) return false;
    const Str path_str(path);
    m_handle = ::dlopen(path_str.c_str(), RTLD_NOW | RTLD_LOCAL);
    return m_handle != nullptr;
}

void DynLib::Close() noexcept {
    if (m_handle != nullptr) {
        ::dlclose(m_handle);
        m_handle = nullptr;
    }
}

void* DynLib::Symbol(cstr name) const noexcept {
    if (m_handle == nullptr || name == nullptr) return nullptr;
    return ::dlsym(m_handle, name);
}

#if !defined(__APPLE__) && !(defined(__linux__) && !defined(__ANDROID__))
ModulePlatform HostModulePlatform() noexcept {
    return ModulePlatform::Linux;
}

bool DynLib::IsModuleMapped(StrView /*path_substring*/) noexcept {
    return false;
}
#endif

} // namespace platform::os
