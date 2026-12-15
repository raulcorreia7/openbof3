#include <engine/core/crash_report.hpp>
#include <foundation/host/zip_mount.hpp>
#include <foundation/io/vfs.hpp>

#include <array>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace engine::core;

Str read_zip_entry(const foundation::io::vfs& vfs, StrView name) {
    auto src = vfs.open(name);
    REQUIRE_MESSAGE(src.has_value(), "expected zip entry missing");
    Str out(static_cast<usize>((*src)->size()), '\0');
    if (!out.empty()) {
        const auto got = (*src)->read_at(0u, std::as_writable_bytes(std::span{out}));
        REQUIRE_MESSAGE((got.has_value() && *got == out.size()), "short zip entry read");
    }
    return out;
}

void assert_no_leaks(StrView text, const char* where) {
    static constexpr std::array<StrView, 9> kForbidden{
        "alice", "bob", "charlie", "/home/", "/Users/", "C:\\Users\\", "slot0.sav", "assets.pk4", "disc.bin",
    };
    for (const StrView token : kForbidden) {
        if (text.contains(token)) {
            throw std::runtime_error(Str("privacy/asset leak ('") + Str(token) + "') in " + where);
        }
    }
}

TEST_CASE("crash_report_test: test_sanitized_bundle_and_forbidden_attachments") {
    namespace fs = std::filesystem;
    const fs::path tmp = fs::temp_directory_path() / "engine_crash_report_test_bundle";
    std::error_code ec;
    fs::remove_all(tmp, ec);

    CrashReportInput input;
    input.bundle_id = "20261214-234000-test";
    input.app_name = "OpenEngine";
    input.app_version = "0.1.0";
    input.platform = "linux-x86_64";
    input.repo_slug = "example/openengine";
    input.summary_title = "Crash in /home/alice/secret/save.sav";
    input.reason = R"(Fatal fault under /Users/bob/Desktop/file and C:\Users\charlie\AppData\Local\cfg)";
    input.raw_log = "[info] user=alice path=/home/alice/secret/save.sav\n"
                    "[warn] mac=/Users/bob/Desktop/file win=C:\\Users\\charlie\\AppData\\data\n";
    input.stack_summary = "#0 0x1000 in /home/alice/build/app";
    input.labels = {"bug", "crash"};
    input.sensitive_tokens = {"alice", "bob", "charlie"};
    input.extra_attachments = {
        {"slot0.sav", "SHOULD_NOT_BE_INCLUDED"},
        {"assets.pk4", "SHOULD_NOT_BE_INCLUDED"},
        {"disc.bin", "SHOULD_NOT_BE_INCLUDED"},
        {"config_summary.toml", "renderer = \"null\"\npath = \"/home/alice/work\"\n"},
    };

    const auto built = create_crash_bundle(tmp.string(), input, 5u);
    REQUIRE_MESSAGE(built.has_value(), (built ? "" : built.error().c_str()));
    REQUIRE_MESSAGE(built->omitted_attachments == 3u, "expected 3 forbidden attachments omitted");
    REQUIRE_MESSAGE((fs::exists(built->share_zip_path) && fs::exists(built->issue_md_path)),
                    "bundle output files missing");
    REQUIRE_MESSAGE(built->github_issue_url.starts_with("https://github.com/example/openengine/issues/new?"),
                    "GitHub issue URL prefix invalid");
    REQUIRE_MESSAGE(built->github_issue_url.size() <= 6000u, "GitHub issue URL exceeded max length");

    assert_no_leaks(built->issue_markdown, "issue_markdown");
    assert_no_leaks(built->github_issue_url, "github_issue_url");

    auto zip = foundation::host::make_zip_mount(built->share_zip_path);
    REQUIRE_MESSAGE(zip.has_value(), "failed to mount share.zip via foundation::host::make_zip_mount");
    foundation::io::vfs vfs;
    vfs.add(*zip);
    const auto entries = vfs.list("");
    REQUIRE_MESSAGE((entries.has_value() && entries->size() == 4u), "expected exactly 4 safe entries in share.zip");

    const Str issue_md = read_zip_entry(vfs, "ISSUE.md");
    const Str meta_toml = read_zip_entry(vfs, "crash_meta.toml");
    const Str log_txt = read_zip_entry(vfs, "sanitized.log");
    const Str cfg_toml = read_zip_entry(vfs, "config_summary.toml");

    REQUIRE_MESSAGE((!issue_md.empty() && !meta_toml.empty() && !log_txt.empty() && !cfg_toml.empty()),
                    "one or more share.zip entries empty");
    assert_no_leaks(issue_md, "zip:ISSUE.md");
    assert_no_leaks(meta_toml, "zip:crash_meta.toml");
    assert_no_leaks(log_txt, "zip:sanitized.log");
    assert_no_leaks(cfg_toml, "zip:config_summary.toml");

    fs::remove_all(tmp, ec);
}

TEST_CASE("crash_report_test: test_last_5_retention_and_unrelated_file") {
    namespace fs = std::filesystem;
    const fs::path tmp = fs::temp_directory_path() / "engine_crash_report_test_retention";
    std::error_code ec;
    fs::remove_all(tmp, ec);
    fs::create_directories(tmp, ec);

    {
        std::ofstream keep(tmp / "keep_me.txt", std::ios::binary);
        keep << "do not touch";
    }

    for (int i = 1; i <= 8; ++i) {
        CrashReportInput in;
        in.bundle_id = "20261214-23000" + std::to_string(i);
        in.summary_title = "Crash #" + std::to_string(i);
        in.reason = "synthetic test";
        in.raw_log = "log line";
        const auto res = create_crash_bundle(tmp.string(), in, 5u);
        REQUIRE_MESSAGE(res.has_value(), (res ? "" : res.error().c_str()));
    }

    // Oldest 3 (1, 2, 3) must be pruned; newest 5 (4..8) + keep_me.txt must remain!
    for (int i = 1; i <= 3; ++i) {
        const Str id = "20261214-23000" + std::to_string(i);
        REQUIRE_MESSAGE(!fs::exists(tmp / (id + ".share.zip")), "old .share.zip was not pruned");
        REQUIRE_MESSAGE(!fs::exists(tmp / (id + ".ISSUE.md")), "old .ISSUE.md was not pruned");
    }
    for (int i = 4; i <= 8; ++i) {
        const Str id = "20261214-23000" + std::to_string(i);
        REQUIRE_MESSAGE(fs::exists(tmp / (id + ".share.zip")), "recent .share.zip missing");
        REQUIRE_MESSAGE(fs::exists(tmp / (id + ".ISSUE.md")), "recent .ISSUE.md missing");
    }
    REQUIRE_MESSAGE(fs::exists(tmp / "keep_me.txt"), "unrelated file was removed by retention");

    fs::remove_all(tmp, ec);
}

TEST_CASE("crash_report: rejects_traversal_bundle_id_and_scrubs_space_usernames") {
    namespace fs = std::filesystem;
    const fs::path tmp = fs::temp_directory_path() / "engine_crash_report_test_sec6";
    std::error_code ec;
    fs::remove_all(tmp, ec);

    // Path-traversal and slash bundle_ids MUST be rejected
    CrashReportInput bad1;
    bad1.bundle_id = "../escape";
    CHECK(!create_crash_bundle(tmp.string(), bad1, 5u).has_value());

    CrashReportInput bad2;
    bad2.bundle_id = "sub/dir";
    CHECK(!create_crash_bundle(tmp.string(), bad2, 5u).has_value());

    CrashReportInput bad3;
    bad3.bundle_id = "bad\\slash";
    CHECK(!create_crash_bundle(tmp.string(), bad3, 5u).has_value());

    // Space-containing usernames must be fully scrubbed up to next path separator
    CrashReportInput space_in;
    space_in.bundle_id = "20261215-001500-spaces";
    space_in.summary_title = "Crash under /home/John Doe/save.sav";
    space_in.reason = R"(mac=/Users/Jane Smith/cfg win=C:\Users\John Doe\AppData\file)";
    space_in.raw_log = "/home/John Doe/work/log.txt\n/Users/Jane Smith/Library/a\nC:\\Users\\John Doe\\AppData\\b\n";
    const auto res = create_crash_bundle(tmp.string(), space_in, 5u);
    REQUIRE(res.has_value());
    CHECK(!res->issue_markdown.contains("John Doe"));
    CHECK(!res->issue_markdown.contains("Jane Smith"));
    CHECK(!res->github_issue_url.contains("John"));
    CHECK(!res->github_issue_url.contains("Jane"));

    auto zip = foundation::host::make_zip_mount(res->share_zip_path);
    REQUIRE(zip.has_value());
    foundation::io::vfs vfs;
    vfs.add(*zip);
    const Str log_txt = read_zip_entry(vfs, "sanitized.log");
    CHECK(!log_txt.contains("John Doe"));
    CHECK(!log_txt.contains("Jane Smith"));
    CHECK(log_txt.contains("<HOME>/work/log.txt"));

    fs::remove_all(tmp, ec);
}

} // namespace
