#include <engine/core/dynlib.hpp>

#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#include <atomic>
#include <filesystem>
#include <string>
#include <windows.h>

namespace engine::core {

namespace {

std::atomic<u64> g_win_tmp_seq{0};

[[nodiscard]] std::wstring utf8_to_wide(StrView utf8) {
    if (utf8.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring wide(static_cast<usize>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), needed);
    return wide;
}

} // namespace

Expected<Str, Str> create_private_temp_dir(StrView prefix) {
    std::error_code ec;
    const std::filesystem::path base = std::filesystem::temp_directory_path(ec);
    if (ec) {
        return std::unexpected(Str("failed to locate temp directory: ") + ec.message());
    }
    const Str safe_prefix = prefix.empty() ? Str("engine_tmp_") : Str(prefix);
    const u64 seq = g_win_tmp_seq.fetch_add(1u, std::memory_order_relaxed) + 1u;
    const std::filesystem::path dir =
        base / (safe_prefix + std::to_string(GetCurrentProcessId()) + "_" + std::to_string(seq));
    std::filesystem::create_directories(dir, ec);
    if (ec) {
        return std::unexpected(Str("failed to create private temp dir: ") + ec.message());
    }
    return dir.string();
}

bool DynLib::open(StrView path) noexcept {
    close();
    const std::wstring wide = utf8_to_wide(path);
    if (wide.empty()) return false;
    handle_ = static_cast<void*>(LoadLibraryW(wide.c_str()));
    return handle_ != nullptr;
}

void DynLib::close() noexcept {
    if (handle_ != nullptr) {
        FreeLibrary(static_cast<HMODULE>(handle_));
        handle_ = nullptr;
    }
}

void* DynLib::symbol(cstr name) const noexcept {
    if (handle_ == nullptr || name == nullptr) return nullptr;
    return reinterpret_cast<void*>(GetProcAddress(static_cast<HMODULE>(handle_), name));
}

bool DynLib::is_module_mapped(StrView path_substring) noexcept {
    const std::wstring wide = utf8_to_wide(path_substring);
    if (wide.empty()) return false;
    return GetModuleHandleW(wide.c_str()) != nullptr;
}

} // namespace engine::core
