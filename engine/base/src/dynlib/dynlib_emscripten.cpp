#include <engine/base/dynlib.hpp>

#include <cstdlib>
#include <filesystem>

namespace core {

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
    return Str(created);
}

bool DynLib::open(StrView /*path*/) noexcept {
    close();
    return false;
}

void DynLib::close() noexcept {
    handle_ = nullptr;
}

void* DynLib::symbol(cstr /*name*/) const noexcept {
    return nullptr;
}

bool DynLib::is_module_mapped(StrView /*path_substring*/) noexcept {
    return false;
}

} // namespace core
