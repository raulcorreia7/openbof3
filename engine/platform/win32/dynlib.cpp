#include <engine/core/utf8.hpp>
#include <engine/platform/dynlib.hpp>

#ifndef NOMINMAX
  #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#include <algorithm>
#include <atomic>
#include <cctype>
#include <filesystem>
#include <string>
// clang-format off
#include <windows.h>
#include <tlhelp32.h>
// clang-format on

namespace platform::os {

using core::cstr;
using core::Expected;
using core::PathFromUtf8;
using core::PathToUtf8;
using core::Str;
using core::StrView;
using core::u32;
using core::u64;

namespace {
constexpr u32 kMaxTempDirAttempts = 16u;
std::atomic<u64> g_win_tmp_seq{0};
} // namespace

ModulePlatform HostModulePlatform() noexcept {
    return ModulePlatform::Windows;
}

Expected<Str, Str> CreatePrivateTempDir(StrView prefix) {
    if (prefix.contains('/') || prefix.contains('\\') || prefix.contains("..") || prefix.contains('\0') ||
        prefix.contains(':') || prefix == ".") {
        return std::unexpected(Str("invalid temp directory prefix"));
    }
    const auto name = PathFromUtf8(prefix.empty() ? StrView("engine_tmp_") : prefix);
    if (name.empty() || name.has_parent_path() || name.has_root_name() || name.is_absolute()) {
        return std::unexpected(Str("invalid temp directory prefix"));
    }
    std::error_code ec;
    const std::filesystem::path base = std::filesystem::temp_directory_path(ec);
    if (ec) {
        return std::unexpected(Str("failed to locate temp directory: ") + ec.message());
    }

    const Str stem = PathToUtf8(name) + std::to_string(static_cast<u64>(::GetCurrentProcessId())) + "_";
    for (u32 attempt = 0; attempt < kMaxTempDirAttempts; ++attempt) {
        const u64 seq = g_win_tmp_seq.fetch_add(1u, std::memory_order_relaxed) + 1u;
        const std::filesystem::path dir = base / PathFromUtf8(stem + std::to_string(seq));
        ec.clear();
        if (std::filesystem::create_directory(dir, ec)) return PathToUtf8(dir);
        if (ec && ec != std::errc::file_exists) {
            return std::unexpected(Str("failed to create private temp dir: ") + ec.message());
        }
    }
    return std::unexpected(Str("failed to find an unused temp directory name"));
}

bool DynLib::Open(StrView path) noexcept {
    Close();
    const auto native = PathFromUtf8(path);
    if (native.empty()) return false;
    m_handle = static_cast<void*>(::LoadLibraryW(native.c_str()));
    return m_handle != nullptr;
}

void DynLib::Close() noexcept {
    if (m_handle != nullptr) {
        ::FreeLibrary(static_cast<HMODULE>(m_handle));
        m_handle = nullptr;
    }
}

void* DynLib::Symbol(cstr name) const noexcept {
    if (m_handle == nullptr || name == nullptr) return nullptr;
    return reinterpret_cast<void*>(::GetProcAddress(static_cast<HMODULE>(m_handle), name));
}

bool DynLib::IsModuleMapped(StrView path_substring) noexcept {
    if (path_substring.empty()) return false;
    try {
        const auto native = PathFromUtf8(path_substring);
        if (!native.empty() && ::GetModuleHandleW(native.c_str()) != nullptr) return true;

        const HANDLE snap =
            ::CreateToolhelp32Snapshot(TH32CS_SNAPMODULE | TH32CS_SNAPMODULE32, ::GetCurrentProcessId());
        if (snap == INVALID_HANDLE_VALUE) return false;
        auto to_lower = [](StrView s) {
            Str out(s);
            std::ranges::transform(out, out.begin(),
                                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return out;
        };
        const Str needle = to_lower(path_substring);
        MODULEENTRY32W entry{};
        entry.dwSize = sizeof(entry);
        bool found = false;
        if (::Module32FirstW(snap, &entry) != 0) {
            do {
                const Str exe_path = to_lower(PathToUtf8(std::filesystem::path(entry.szExePath)));
                const Str mod_name = to_lower(PathToUtf8(std::filesystem::path(entry.szModule)));
                if (exe_path.contains(needle) || mod_name.contains(needle)) {
                    found = true;
                    break;
                }
            } while (::Module32NextW(snap, &entry) != 0);
        }
        ::CloseHandle(snap);
        return found;
    } catch (...) {
        return false;
    }
}

} // namespace platform::os
