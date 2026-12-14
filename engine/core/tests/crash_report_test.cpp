#include <engine/core/crash_report.hpp>

#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include <zip.h>

namespace {

using namespace engine::core;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

Str read_zip_entry(zip_t* za, const char* name) {
    zip_stat_t st{};
    check(zip_stat(za, name, 0, &st) == 0, "expected zip entry missing");
    zip_file_t* zf = zip_fopen(za, name, 0);
    check(zf != nullptr, "zip_fopen failed");
    Str out(static_cast<usize>(st.size), '\0');
    if (st.size > 0u) {
        const zip_int64_t got = zip_fread(zf, out.data(), st.size);
        check(got >= 0 && std::cmp_equal(got, st.size), "zip_fread short read");
    }
    (void)zip_fclose(zf);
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

void test_sanitized_bundle_and_forbidden_attachments() {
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
    check(built.has_value(), built ? "" : built.error().c_str());
    check(built->omitted_attachments == 3u, "expected 3 forbidden attachments omitted");
    check(fs::exists(built->share_zip_path) && fs::exists(built->issue_md_path), "bundle output files missing");
    check(built->github_issue_url.starts_with("https://github.com/example/openengine/issues/new?"),
          "GitHub issue URL prefix invalid");
    check(built->github_issue_url.size() <= 6000u, "GitHub issue URL exceeded max length");

    assert_no_leaks(built->issue_markdown, "issue_markdown");
    assert_no_leaks(built->github_issue_url, "github_issue_url");

    int err = 0;
    zip_t* za = zip_open(built->share_zip_path.c_str(), ZIP_RDONLY, &err);
    check(za != nullptr, "failed to re-open share.zip via libzip");
    const zip_int64_t num_entries = zip_get_num_entries(za, 0);
    check(num_entries == 4, "expected exactly 4 safe entries in share.zip");

    const Str issue_md = read_zip_entry(za, "ISSUE.md");
    const Str meta_toml = read_zip_entry(za, "crash_meta.toml");
    const Str log_txt = read_zip_entry(za, "sanitized.log");
    const Str cfg_toml = read_zip_entry(za, "config_summary.toml");
    (void)zip_close(za);

    check(!issue_md.empty() && !meta_toml.empty() && !log_txt.empty() && !cfg_toml.empty(),
          "one or more share.zip entries empty");
    assert_no_leaks(issue_md, "zip:ISSUE.md");
    assert_no_leaks(meta_toml, "zip:crash_meta.toml");
    assert_no_leaks(log_txt, "zip:sanitized.log");
    assert_no_leaks(cfg_toml, "zip:config_summary.toml");

    fs::remove_all(tmp, ec);
}

void test_last_5_retention_and_unrelated_file() {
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
        check(res.has_value(), res ? "" : res.error().c_str());
    }

    // Oldest 3 (1, 2, 3) must be pruned; newest 5 (4..8) + keep_me.txt must remain!
    for (int i = 1; i <= 3; ++i) {
        const Str id = "20261214-23000" + std::to_string(i);
        check(!fs::exists(tmp / (id + ".share.zip")), "old .share.zip was not pruned");
        check(!fs::exists(tmp / (id + ".ISSUE.md")), "old .ISSUE.md was not pruned");
    }
    for (int i = 4; i <= 8; ++i) {
        const Str id = "20261214-23000" + std::to_string(i);
        check(fs::exists(tmp / (id + ".share.zip")), "recent .share.zip missing");
        check(fs::exists(tmp / (id + ".ISSUE.md")), "recent .ISSUE.md missing");
    }
    check(fs::exists(tmp / "keep_me.txt"), "unrelated file was removed by retention");

    fs::remove_all(tmp, ec);
}

} // namespace

int main() {
    try {
        test_sanitized_bundle_and_forbidden_attachments();
        test_last_5_retention_and_unrelated_file();
        std::cout
            << "[engine_core_crash_report] PASS (sanitization=0 leaks, omitted=3 forbidden, retention=5/8 kept)\n";
    } catch (const std::exception& err) {
        std::cerr << err.what() << '\n';
        return 1;
    }
    return 0;
}
