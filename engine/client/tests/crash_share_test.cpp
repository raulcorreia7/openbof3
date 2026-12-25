#include <engine/client/crash_share.hpp>

#include <doctest/doctest.h>
#include <filesystem>
#include <vector>

namespace {

using namespace client;

TEST_CASE("crash_share_test: test_one_click_share_sink_and_url_validation") {
    std::vector<Str> opened_urls;
    std::vector<Str> clipboard_texts;
    const CrashShareSink sink{
        .open_url =
            [&](StrView url) {
                opened_urls.emplace_back(url);
                return true;
            },
        .set_clipboard =
            [&](StrView text) {
                clipboard_texts.emplace_back(text);
                return true;
            },
    };

    // Valid folder open -> file:// URL
    REQUIRE_MESSAGE(OpenCrashFolder("/tmp/engine_crash_share_dir", &sink), "open_crash_folder failed");
    REQUIRE_MESSAGE((opened_urls.size() == 1u && opened_urls[0].starts_with("file:///")),
                    "open_crash_folder must emit file:/// URL");

    // Traversal rejected
    REQUIRE_MESSAGE(!OpenCrashFolder("/tmp/../etc", &sink), "path traversal must be rejected");

    // Valid https:// GitHub issue URL accepted; unsafe schemes rejected
    REQUIRE_MESSAGE(OpenGithubIssue("https://github.com/example/engine/issues/new?title=Crash", &sink),
                    "valid https GitHub URL failed");
    REQUIRE_MESSAGE(!OpenGithubIssue("javascript:alert(1)", &sink), "javascript: URL must be rejected");
    REQUIRE_MESSAGE(!OpenGithubIssue("http://github.com/example/engine/issues/new", &sink),
                    "http: URL must be rejected");
    REQUIRE_MESSAGE(!OpenGithubIssue("file:///etc/passwd", &sink), "file: URL must be rejected for GitHub issue");
    REQUIRE_MESSAGE(opened_urls.size() == 2u, "unexpected URL count");

    // Clipboard copy
    REQUIRE_MESSAGE(CopyCrashSummary("# Crash Report\nSummary", &sink), "copy_crash_summary failed");
    REQUIRE_MESSAGE(!CopyCrashSummary("", &sink), "empty clipboard summary must be rejected");
    REQUIRE_MESSAGE((clipboard_texts.size() == 1u && clipboard_texts[0].contains("Crash Report")),
                    "clipboard summary content mismatch");
}

TEST_CASE("crash_share_test: test_default_crash_dir") {
    REQUIRE_MESSAGE(!DefaultCrashDir("", "TestApp").has_value(), "empty org must fail");
    const auto dir = DefaultCrashDir("OpenEngineTestOrg", "CrashShareUnitTest");
    REQUIRE_MESSAGE((dir.has_value() && dir->ends_with("crashes")), "default_crash_dir failed");
    const auto pref_dir = std::filesystem::path(*dir).parent_path();
    CHECK(pref_dir.filename() == "CrashShareUnitTest");
#ifdef ENGINE_HAS_SDL3
    CHECK(std::filesystem::is_directory(pref_dir));
#endif
}

} // namespace
