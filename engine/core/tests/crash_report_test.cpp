#include <engine/core/crash_report.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/core/zip/mount.hpp>

#include <array>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
namespace fs = std::filesystem;

using namespace core;

std::expected<std::shared_ptr<const io::Mount>, io::VfsError> MountZipFromDisk(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in.good());
    std::vector<byte> bytes;
    in.seekg(0, std::ios::end);
    const auto sz = in.tellg();
    in.seekg(0, std::ios::beg);
    if (sz > 0) {
        bytes.resize(static_cast<usize>(sz));
        in.read(reinterpret_cast<char*>(bytes.data()), sz);
    }
    return io::MakeZipMount(std::make_shared<io::MemorySource>(std::move(bytes)));
}

Str ReadZipEntry(const io::Vfs& vfs, StrView name) {
    auto src = vfs.Open(name);
    REQUIRE_MESSAGE(src.has_value(), "expected zip entry missing");
    Str out(static_cast<usize>((*src)->size()), '\0');
    if (!out.empty()) {
        const auto got = (*src)->ReadAt(0u, std::as_writable_bytes(std::span{out}));
        REQUIRE_MESSAGE((got.has_value() && *got == out.size()), "short zip entry read");
    }
    return out;
}

void AssertNoLeaks(StrView text, const char* where) {
    static constexpr std::array<StrView, 9> kForbidden{
        "alice", "bob", "charlie", "/home/", "/Users/", "C:\\Users\\", "slot0.sav", "assets.zip", "disc.bin",
    };
    for (const StrView token : kForbidden) {
        if (text.contains(token)) {
            throw std::runtime_error(Str("privacy/asset leak ('") + Str(token) + "') in " + where);
        }
    }
}

TEST_CASE("crash_report_test: test_sanitized_bundle_and_forbidden_attachments") {
    const fixtures::TemporaryDirectory temporary;
    const auto tmp = temporary.Path();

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
        {"assets.zip", "SHOULD_NOT_BE_INCLUDED"},
        {"disc.bin", "SHOULD_NOT_BE_INCLUDED"},
        {"config_summary.toml", "renderer = \"null\"\npath = \"/home/alice/work\"\n"},
    };

    const auto built = CreateCrashBundle(tmp.string(), input, 5u);
    REQUIRE_MESSAGE(built.has_value(), (built ? "" : built.error().c_str()));
    REQUIRE_MESSAGE(built->omitted_attachments == 3u, "expected 3 forbidden attachments omitted");
    REQUIRE_MESSAGE((fs::exists(built->share_zip_path) && fs::exists(built->issue_md_path)),
                    "bundle output files missing");
    REQUIRE_MESSAGE(built->github_issue_url.starts_with("https://github.com/example/openengine/issues/new?"),
                    "GitHub issue URL prefix invalid");
    REQUIRE_MESSAGE(built->github_issue_url.size() <= 6000u, "GitHub issue URL exceeded max length");

    AssertNoLeaks(built->issue_markdown, "issue_markdown");
    AssertNoLeaks(built->github_issue_url, "github_issue_url");

    auto zip = MountZipFromDisk(built->share_zip_path);
    REQUIRE_MESSAGE(zip.has_value(), "failed to mount share.zip via io::MakeZipMount");
    io::Vfs vfs;
    vfs.Add(*zip);
    const auto entries = vfs.List("");
    REQUIRE_MESSAGE((entries.has_value() && entries->size() == 4u), "expected exactly 4 safe entries in share.zip");

    const Str issue_md = ReadZipEntry(vfs, "ISSUE.md");
    const Str meta_toml = ReadZipEntry(vfs, "crash_meta.toml");
    const Str log_txt = ReadZipEntry(vfs, "sanitized.log");
    const Str cfg_toml = ReadZipEntry(vfs, "config_summary.toml");

    REQUIRE_MESSAGE((!issue_md.empty() && !meta_toml.empty() && !log_txt.empty() && !cfg_toml.empty()),
                    "one or more share.zip entries empty");
    AssertNoLeaks(issue_md, "zip:ISSUE.md");
    AssertNoLeaks(meta_toml, "zip:crash_meta.toml");
    AssertNoLeaks(log_txt, "zip:sanitized.log");
    AssertNoLeaks(cfg_toml, "zip:config_summary.toml");
}

TEST_CASE("crash_report_test: test_last_5_retention_and_unrelated_file") {

    const fixtures::TemporaryDirectory temporary;
    const auto tmp = temporary.Path();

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
        const auto res = CreateCrashBundle(tmp.string(), in, 5u);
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
}

TEST_CASE("crash_report: rejects_traversal_bundle_id_and_scrubs_space_usernames") {
    const fixtures::TemporaryDirectory temporary;
    const auto tmp = temporary.Path();

    // Path-traversal and slash bundle_ids MUST be rejected
    CrashReportInput bad1;
    bad1.bundle_id = "../escape";
    CHECK(!CreateCrashBundle(tmp.string(), bad1, 5u).has_value());

    CrashReportInput bad2;
    bad2.bundle_id = "sub/dir";
    CHECK(!CreateCrashBundle(tmp.string(), bad2, 5u).has_value());

    CrashReportInput bad3;
    bad3.bundle_id = "bad\\slash";
    CHECK(!CreateCrashBundle(tmp.string(), bad3, 5u).has_value());

    // Space-containing usernames must be fully scrubbed up to next path separator
    CrashReportInput space_in;
    space_in.bundle_id = "20261215-001500-spaces";
    space_in.summary_title = "Crash under /home/John Doe/save.sav";
    space_in.reason = R"(mac=/Users/Jane Smith/cfg win=C:\Users\John Doe\AppData\file)";
    space_in.raw_log = "/home/John Doe/work/log.txt\n/Users/Jane Smith/Library/a\nC:\\Users\\John Doe\\AppData\\b\n";
    const auto res = CreateCrashBundle(tmp.string(), space_in, 5u);
    REQUIRE(res.has_value());
    CHECK(!res->issue_markdown.contains("John Doe"));
    CHECK(!res->issue_markdown.contains("Jane Smith"));
    CHECK(!res->github_issue_url.contains("John"));
    CHECK(!res->github_issue_url.contains("Jane"));

    auto zip = MountZipFromDisk(res->share_zip_path);
    REQUIRE(zip.has_value());
    io::Vfs vfs;
    vfs.Add(*zip);
    const Str log_txt = ReadZipEntry(vfs, "sanitized.log");
    CHECK(!log_txt.contains("John Doe"));
    CHECK(!log_txt.contains("Jane Smith"));
    CHECK(log_txt.contains("<HOME>/work/log.txt"));
}
} // namespace
