#include <engine/core/dynlib.hpp>

#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <filesystem>
#if defined(__linux__)
#  include <link.h>
#endif

namespace engine::core {

Expected<Str, Str> create_private_temp_dir(StrView prefix) {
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

bool DynLib::open(StrView path) noexcept {
    close();
    if (path.empty()) return false;
    const Str path_str(path);
    handle_ = ::dlopen(path_str.c_str(), RTLD_NOW | RTLD_LOCAL);
    return handle_ != nullptr;
}

void DynLib::close() noexcept {
    if (handle_ != nullptr) {
        ::dlclose(handle_);
        handle_ = nullptr;
    }
}

void* DynLib::symbol(cstr name) const noexcept {
    if (handle_ == nullptr || name == nullptr) return nullptr;
    return ::dlsym(handle_, name);
}

bool DynLib::is_module_mapped(StrView path_substring) noexcept {
    if (path_substring.empty()) return false;
#if defined(__linux__)
    struct SearchCtx {
        StrView needle;
        bool found = false;
    };
    SearchCtx ctx{path_substring, false};
    ::dl_iterate_phdr(
        [](struct dl_phdr_info* info, size_t, void* data) -> int {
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
#else
    return false;
#endif
}

} // namespace engine::core
