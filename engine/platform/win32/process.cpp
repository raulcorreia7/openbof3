#include <engine/platform/process.hpp>

#include <string>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

namespace platform::os::internal {
namespace {

[[nodiscard]] core::Expected<std::wstring, core::Str> Utf8ToWide(core::StrView utf8) {
    if (utf8.empty()) return std::wstring{};
    const int needed =
        MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) {
        return std::unexpected(core::Str{"process: invalid UTF-8 in command line"});
    }
    std::wstring out(static_cast<core::usize>(needed), L'\0');
    const int written = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, utf8.data(), static_cast<int>(utf8.size()),
                                            out.data(), needed);
    if (written <= 0) {
        return std::unexpected(core::Str{"process: failed to encode UTF-16 command line"});
    }
    return out;
}

} // namespace

core::Expected<int, core::Str> SpawnAndWaitOs(const std::vector<core::Str>& argv) {
    auto wcmdline = Utf8ToWide(BuildWindowsCommandLine(argv));
    if (!wcmdline) return std::unexpected(std::move(wcmdline.error()));
    wcmdline->push_back(L'\0');
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, wcmdline->data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        return std::unexpected(core::Str{"process: failed to launch executable"});
    }
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return static_cast<int>(code);
}

} // namespace platform::os::internal
