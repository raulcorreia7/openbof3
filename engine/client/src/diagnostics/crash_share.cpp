#include <engine/client/crash_share.hpp>

#ifdef ENGINE_HAS_SDL3
  #include <SDL3/SDL_clipboard.h>
  #include <SDL3/SDL_filesystem.h>
  #include <SDL3/SDL_misc.h>
#endif

#include <filesystem>

namespace engine::client {

namespace {

[[nodiscard]] bool invoke_open_url(const Str& url, const CrashShareSink* sink) {
    if (sink != nullptr && sink->open_url != nullptr) {
        return sink->open_url(url.c_str(), sink->userdata);
    }
#ifdef ENGINE_HAS_SDL3
    return SDL_OpenURL(url.c_str());
#else
    return false;
#endif
}

[[nodiscard]] bool invoke_set_clipboard(const Str& text, const CrashShareSink* sink) {
    if (sink != nullptr && sink->set_clipboard != nullptr) {
        return sink->set_clipboard(text.c_str(), sink->userdata);
    }
#ifdef ENGINE_HAS_SDL3
    return SDL_SetClipboardText(text.c_str());
#else
    return false;
#endif
}

} // namespace

bool open_crash_folder(StrView crash_dir, const CrashShareSink* sink) {
    if (crash_dir.empty() || crash_dir.contains("..")) return false;
    std::error_code ec;
    const auto abs_path = std::filesystem::weakly_canonical(std::filesystem::path(crash_dir), ec);
    const Str path_str = ec ? Str(crash_dir) : abs_path.generic_string();
    const Str file_url = path_str.starts_with('/') ? ("file://" + path_str) : ("file:///" + path_str);
    return invoke_open_url(file_url, sink);
}

bool open_github_issue(StrView prefilled_url, const CrashShareSink* sink) {
    if (!prefilled_url.starts_with("https://")) return false;
    return invoke_open_url(Str(prefilled_url), sink);
}

bool copy_crash_summary(StrView issue_markdown, const CrashShareSink* sink) {
    if (issue_markdown.empty()) return false;
    return invoke_set_clipboard(Str(issue_markdown), sink);
}

Expected<Str, Str> default_crash_dir(StrView org, StrView app) {
    if (org.empty() || app.empty()) {
        return std::unexpected(Str("org and app must be non-empty"));
    }
#ifdef ENGINE_HAS_SDL3
    const Str org_str(org);
    const Str app_str(app);
    char* pref = SDL_GetPrefPath(org_str.c_str(), app_str.c_str());
    if (pref == nullptr) {
        return std::unexpected(Str("SDL_GetPrefPath failed: ") + SDL_GetError());
    }
    const std::filesystem::path crash_path = std::filesystem::path(pref) / "crashes";
    SDL_free(pref);
    return crash_path.string();
#else
    const std::filesystem::path crash_path = std::filesystem::temp_directory_path() / Str(org) / Str(app) / "crashes";
    return crash_path.string();
#endif
}

} // namespace engine::client
