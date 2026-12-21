#include <engine/core/dynlib.hpp>
#include <foundation/paths/utf8.hpp>

#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#include <atomic>
#include <filesystem>
#include <string>
#include <windows.h>

namespace engine::core {

using foundation::paths::path_from_utf8;
using foundation::paths::path_to_utf8;

namespace {
std::atomic<u64> g_win_tmp_seq{0};
}

Expected<Str, Str> create_private_temp_dir(StrView prefix) {
    const auto name = path_from_utf8(prefix.empty() ? StrView("engine_tmp_") : prefix);
    if (name.empty() || name.has_parent_path()) return std::unexpected(Str("invalid temp directory prefix"));
    std::error_code ec;
    const std::filesystem::path base = std::filesystem::temp_directory_path(ec);
    if (ec) {
        return std::unexpected(Str("failed to locate temp directory: ") + ec.message());
    }

    // Only the creator owns the directory and may remove its tree after unloading.
    const Str stem = path_to_utf8(name) + std::to_string(static_cast<u64>(::GetCurrentProcessId())) + "_";
    for (u32 attempt = 0; attempt < 16; ++attempt) {
        const u64 seq = g_win_tmp_seq.fetch_add(1u, std::memory_order_relaxed) + 1u;
        const std::filesystem::path dir = base / path_from_utf8(stem + std::to_string(seq));
        ec.clear();
        if (std::filesystem::create_directory(dir, ec)) return path_to_utf8(dir);
        if (ec && ec != std::errc::file_exists) {
            return std::unexpected(Str("failed to create private temp dir: ") + ec.message());
        }
    }
    return std::unexpected(Str("failed to find an unused temp directory name"));
}

bool DynLib::open(StrView path) noexcept {
    close();
    const auto native = path_from_utf8(path);
    if (native.empty()) return false;
    handle_ = static_cast<void*>(::LoadLibraryW(native.c_str()));
    return handle_ != nullptr;
}

void DynLib::close() noexcept {
    if (handle_ != nullptr) {
        ::FreeLibrary(static_cast<HMODULE>(handle_));
        handle_ = nullptr;
    }
}

void* DynLib::symbol(cstr name) const noexcept {
    if (handle_ == nullptr || name == nullptr) return nullptr;
    return reinterpret_cast<void*>(::GetProcAddress(static_cast<HMODULE>(handle_), name));
}

bool DynLib::is_module_mapped(StrView path_substring) noexcept {
    const auto native = path_from_utf8(path_substring);
    if (native.empty()) return false;
    return ::GetModuleHandleW(native.c_str()) != nullptr;
}

} // namespace engine::core
