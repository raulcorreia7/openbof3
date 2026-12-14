#pragma once

// One-click player crash-share UX in engine::client via SDL3:
//   - open_crash_folder()   -> file:// URL via SDL_OpenURL
//   - open_github_issue()   -> validated https:// URL via SDL_OpenURL
//   - copy_crash_summary()  -> UTF-8 markdown via SDL_SetClipboardText
//   - default_crash_dir()   -> SDL_GetPrefPath + "crashes" (freed via SDL_free)
// Zero single-impl virtual interfaces; optional function-pointer sink for headless tests.

#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

namespace engine::client {

using namespace engine::types;
using engine::core::Str;
using engine::core::StrView;

struct CrashShareSink {
    bool (*open_url)(const char* url, void* userdata) = nullptr;
    bool (*set_clipboard)(const char* text, void* userdata) = nullptr;
    void* userdata = nullptr;
};

[[nodiscard]] bool open_crash_folder(StrView crash_dir, const CrashShareSink* sink = nullptr);
[[nodiscard]] bool open_github_issue(StrView prefilled_url, const CrashShareSink* sink = nullptr);
[[nodiscard]] bool copy_crash_summary(StrView issue_markdown, const CrashShareSink* sink = nullptr);
[[nodiscard]] Expected<Str, Str> default_crash_dir(StrView org, StrView app);

} // namespace engine::client
