#include <engine/core/utf8.hpp>
#include <engine/platform/os.hpp>
#include <engine/platform/paths.hpp>

#include <cstdlib>
#include <filesystem>

#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace platform {

core::Str DefaultUserDataDir(core::StrView app_name) {
    if (app_name.empty()) return {};
    const std::filesystem::path name = core::PathFromUtf8(app_name);
    for (const wchar_t* env_key : {L"LOCALAPPDATA", L"APPDATA", L"USERPROFILE", L"HOME"}) {
        if (const wchar_t* base = _wgetenv(env_key); base != nullptr && *base != L'\0') {
            return core::PathToUtf8(std::filesystem::path{base} / name);
        }
    }
    return {};
}

namespace os {

core::Str ExecutableDir() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0u) return {};
        if (len < buf.size()) {
            buf.resize(len);
            return core::PathToUtf8(std::filesystem::path{buf}.parent_path());
        }
        if (buf.size() >= 32768u) return {};
        buf.resize(buf.size() * 2u);
    }
}

} // namespace os
} // namespace platform
