#include <engine/core/dynlib.hpp>

#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#if defined(__linux__)
  #include <link.h>
#elif defined(__APPLE__)
  #include <mach-o/dyld.h>
#endif

namespace core {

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

bool DynLib::IsModuleMapped(StrView path_substring) noexcept {
    if (path_substring.empty()) return false;
#if defined(__linux__)
    struct SearchCtx {
        StrView needle;
        bool found = false;
    };
    SearchCtx ctx{path_substring, false};
    ::dl_iterate_phdr(
        [](struct dl_phdr_info* info, usize, void* data) -> int {
            auto* s = static_cast<SearchCtx*>(data);
            if (info != nullptr && info->dlpi_name != nullptr && info->dlpi_name[0] != '\0') {
                if (StrView{info->dlpi_name}.contains(s->needle)) {
                    s->found = true;
                    return 1;
                }
            }
            return 0;
        },
        &ctx);
    return ctx.found;
#elif defined(__APPLE__)
    const u32 count = ::_dyld_image_count();
    for (u32 i = 0u; i < count; ++i) {
        const char* name = ::_dyld_get_image_name(i);
        if (name != nullptr && StrView{name}.contains(path_substring)) {
            return true;
        }
    }
    return false;
#else
    return false;
#endif
}

} // namespace core
