#pragma once

// One-click player crash-share UX in client via SDL3:
//   - open_crash_folder()   -> file:// URL via SDL_OpenURL
//   - open_github_issue()   -> validated https:// URL via SDL_OpenURL
//   - copy_crash_summary()  -> UTF-8 markdown via SDL_SetClipboardText
//   - default_crash_dir()   -> SDL_GetPrefPath + "crashes" (freed via SDL_free)
// Zero single-impl virtual interfaces; optional callback sink for headless tests.

#include <engine/base/math.hpp>
#include <engine/base/strings.hpp>

#include <functional>

namespace client {

using namespace core;
using core::Str;
using core::StrView;

struct CrashShareSink {
    std::function<bool(StrView)> open_url;
    std::function<bool(StrView)> set_clipboard;
};

[[nodiscard]] bool open_crash_folder(StrView crash_dir, const CrashShareSink* sink = nullptr);
[[nodiscard]] bool open_github_issue(StrView prefilled_url, const CrashShareSink* sink = nullptr);
[[nodiscard]] bool copy_crash_summary(StrView issue_markdown, const CrashShareSink* sink = nullptr);
[[nodiscard]] Expected<Str, Str> default_crash_dir(StrView org, StrView app);

} // namespace client
