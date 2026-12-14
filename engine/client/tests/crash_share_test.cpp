#include <engine/client/crash_share.hpp>

#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {

using namespace engine::client;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

struct MockSinkState {
    std::vector<Str> opened_urls;
    std::vector<Str> clipboard_texts;
};

bool mock_open_url(const char* url, void* userdata) {
    auto* state = static_cast<MockSinkState*>(userdata);
    state->opened_urls.emplace_back(url);
    return true;
}

bool mock_set_clipboard(const char* text, void* userdata) {
    auto* state = static_cast<MockSinkState*>(userdata);
    state->clipboard_texts.emplace_back(text);
    return true;
}

void test_one_click_share_sink_and_url_validation() {
    MockSinkState state;
    const CrashShareSink sink{&mock_open_url, &mock_set_clipboard, &state};

    // Valid folder open -> file:// URL
    check(open_crash_folder("/tmp/engine_crash_share_dir", &sink), "open_crash_folder failed");
    check(state.opened_urls.size() == 1u && state.opened_urls[0].starts_with("file:///"),
          "open_crash_folder must emit file:/// URL");

    // Traversal rejected
    check(!open_crash_folder("/tmp/../etc", &sink), "path traversal must be rejected");

    // Valid https:// GitHub issue URL accepted; unsafe schemes rejected
    check(open_github_issue("https://github.com/example/engine/issues/new?title=Crash", &sink),
          "valid https GitHub URL failed");
    check(!open_github_issue("javascript:alert(1)", &sink), "javascript: URL must be rejected");
    check(!open_github_issue("http://github.com/example/engine/issues/new", &sink), "http: URL must be rejected");
    check(!open_github_issue("file:///etc/passwd", &sink), "file: URL must be rejected for GitHub issue");
    check(state.opened_urls.size() == 2u, "unexpected URL count");

    // Clipboard copy
    check(copy_crash_summary("# Crash Report\nSummary", &sink), "copy_crash_summary failed");
    check(!copy_crash_summary("", &sink), "empty clipboard summary must be rejected");
    check(state.clipboard_texts.size() == 1u && state.clipboard_texts[0].contains("Crash Report"),
          "clipboard summary content mismatch");
}

void test_default_crash_dir() {
    check(!default_crash_dir("", "TestApp").has_value(), "empty org must fail");
    const auto dir = default_crash_dir("OpenEngineTestOrg", "CrashShareUnitTest");
    check(dir.has_value() && dir->ends_with("crashes"), "default_crash_dir failed");
    // Clean up SDL_GetPrefPath parent directory created during unit test
    std::error_code ec;
    const std::filesystem::path pref_dir = std::filesystem::path(*dir).parent_path();
    if (pref_dir.string().contains("CrashShareUnitTest")) {
        std::filesystem::remove_all(pref_dir, ec);
    }
}

} // namespace

int main() {
    try {
        test_one_click_share_sink_and_url_validation();
        test_default_crash_dir();
        std::cout << "[engine_client_crash_share] PASS (open_folder, open_issue https-only, clipboard, pref_path)\n";
    } catch (const std::exception& err) {
        std::cerr << err.what() << '\n';
        return 1;
    }
    return 0;
}
