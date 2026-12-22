#include <engine/base/platform/directory_mount.hpp>
#include <engine/base/platform/files.hpp>
#include <engine/base/types.hpp>

#include <array>
#include <doctest/doctest.h>
#include <filesystem>
#include <fixtures/temporary_directory.hpp>
#include <fstream>
#include <latch>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if !defined(_WIN32)
  #include <sys/stat.h>
  #include <unistd.h>
#endif

namespace {
namespace fs = std::filesystem;
using namespace core;
using io::vfs_error;

void write(const fs::path& path, std::string_view text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

std::string read_all(const io::vfs& table, std::string_view path) {
    auto source = table.open(path);
    if (!source) return "<error>";
    std::string out(static_cast<usize>((*source)->size()), '\0');
    const auto count = (*source)->read_at(0, std::as_writable_bytes(std::span(out)));
    return count && *count == out.size() ? out : "<short>";
}

std::string read_range(const io::byte_source& source, u64 offset, usize count) {
    std::string out(count, '\0');
    const auto got = source.read_at(offset, std::as_writable_bytes(std::span(out)));
    if (!got) return "<error>";
    out.resize(*got);
    return out;
}

bool lists(const std::expected<std::vector<io::dir_entry>, vfs_error>& actual,
           const std::vector<io::dir_entry>& wanted) {
    return actual.has_value() && *actual == wanted;
}

void test_reads_and_overlay(const fs::path& root) {
    write(root / "base/BIN/FIELD.DAT", "base-field");
    write(root / "base/BIN/WORLD.DAT", "base-world");
    write(root / "base/readme.txt", "hello");
    write(root / "mod/bin/field.dat", "mod");
    auto base = platform::make_directory_mount(root / "base");
    auto mod = platform::make_directory_mount(root / "mod");
    CHECK((base.has_value() && mod.has_value()));
    if (!base || !mod) return;

    io::vfs table;
    table.add(*base);
    const auto mod_id = table.add(*mod);
    CHECK(read_all(table, "BIN/Field.dat;1") == "mod");
    CHECK(read_all(table, "bin/world.dat") == "base-world");
    CHECK(table.stat("readme.txt")->size == 5);
    CHECK(lists(table.list("bin"), {{"field.dat", false}, {"world.dat", false}}));
    CHECK(lists(table.list(""), {{"bin", true}, {"readme.txt", false}}));
    CHECK(table.stat("bin/none") == std::unexpected(vfs_error::not_found));
    table.remove(mod_id);
    CHECK(read_all(table, "bin/field.dat") == "base-field");

    std::array<std::byte, 4> out{};
    CHECK((table.read_range("bin/world.dat", 5, out) == 4u && out[0] == std::byte{'w'}));
    CHECK(table.read_range("bin/world.dat", 11, out) == std::unexpected(vfs_error::out_of_range));
}

#if !defined(_WIN32)
void test_links_and_special_files(const fs::path& root) {
    write(root / "secret", "outside");
    write(root / "tree/inside", "inside");
    write(root / "tree/real/x", "x");
    fs::create_symlink(root / "secret", root / "tree/link");
    fs::create_directory_symlink(root, root / "tree/up");
    ::mkfifo((root / "tree/pipe").c_str(), 0600);

    auto tree = platform::make_directory_mount(root / "tree");
    CHECK(tree.has_value());
    if (!tree) return;
    io::vfs table;
    table.add(*tree);
    CHECK(lists(table.list(""), {{"inside", false}, {"real", true}}));
    CHECK(table.stat("link") == std::unexpected(vfs_error::not_found));
    CHECK(table.stat("up/secret") == std::unexpected(vfs_error::not_found));
    CHECK(table.stat("pipe") == std::unexpected(vfs_error::not_found));

    // A directory swapped for a link after indexing is refused, not followed.
    fs::rename(root / "tree/real", root / "tree/moved");
    write(root / "elsewhere/x", "escaped");
    fs::create_directory_symlink(root / "elsewhere", root / "tree/real");
    CHECK(table.open("real/x") == std::unexpected(vfs_error::denied));
    // A file replaced by a link is refused too.
    fs::remove(root / "tree/inside");
    fs::create_symlink(root / "secret", root / "tree/inside");
    CHECK(table.open("inside") == std::unexpected(vfs_error::denied));
}
#else
void test_links_and_special_files(const fs::path& root) {
    write(root / "secret", "outside");
    write(root / "tree/inside", "inside");
    write(root / "tree/real/x", "x");
    std::error_code error;
    fs::create_symlink(root / "secret", root / "tree/link", error);
    if (error) return; // Link creation needs SeCreateSymbolicLinkPrivilege or Developer Mode.
    fs::create_directory_symlink(root, root / "tree/up", error);
    if (error) return;

    auto tree = platform::make_directory_mount(root / "tree");
    CHECK(tree.has_value());
    if (!tree) return;
    io::vfs table;
    table.add(*tree);
    CHECK(lists(table.list(""), {{"inside", false}, {"real", true}}));
    CHECK(table.stat("link") == std::unexpected(vfs_error::not_found));
    CHECK(table.stat("up/secret") == std::unexpected(vfs_error::not_found));

    // A directory swapped for a reparse point after indexing is refused, not followed.
    fs::rename(root / "tree/real", root / "tree/moved");
    write(root / "elsewhere/x", "escaped");
    fs::create_directory_symlink(root / "elsewhere", root / "tree/real", error);
    if (!error) CHECK(table.open("real/x") == std::unexpected(vfs_error::denied));
    // A file replaced by a reparse point is refused too.
    fs::remove(root / "tree/inside");
    fs::create_symlink(root / "secret", root / "tree/inside", error);
    if (!error) CHECK(table.open("inside") == std::unexpected(vfs_error::denied));
}
#endif

void test_rejected_trees(const fs::path& root) {
#if !defined(_WIN32)
    write(root / "case/A.BIN", "1");
    write(root / "case/a.bin", "2");
    CHECK(platform::make_directory_mount(root / "case") == std::unexpected(vfs_error::ambiguous));
    write(root / "colon/a:b", "1");
    CHECK(platform::make_directory_mount(root / "colon") == std::unexpected(vfs_error::invalid_path));
#endif
    write(root / "many/a", "1");
    write(root / "many/b", "2");
    CHECK(platform::make_directory_mount(root / "many", {.max_files = 1}) == std::unexpected(vfs_error::too_large));
    write(root / "deep/1/2/3/f", "1");
    CHECK(platform::make_directory_mount(root / "deep", {.max_depth = 2}) == std::unexpected(vfs_error::too_large));
    CHECK(platform::make_directory_mount(root / "deep", {.max_depth = 3}).has_value());
    CHECK(platform::make_directory_mount(root / "missing") == std::unexpected(vfs_error::not_found));
    CHECK(platform::make_directory_mount(root / "many/a") == std::unexpected(vfs_error::denied));
}

void test_open_file_source(const fs::path& root) {
    write(root / "bytes.bin", "0123456789");

    auto source = platform::open_file_source(root / "bytes.bin");
    REQUIRE(source);
    CHECK((*source)->size() == 10);
    std::array<std::byte, 4> out{};
    CHECK(read_range(**source, 0, 4) == "0123");
    CHECK(read_range(**source, 8, 4) == "89");
    CHECK(read_range(**source, 10, 4).empty());
    CHECK((**source).read_at(10, out) == 0u);
    CHECK((**source).read_at(0, std::span<std::byte>()) == 0u);
    CHECK((**source).read_at(11, out) == std::unexpected(io::read_error::out_of_range));
    CHECK((**source).read_at(std::numeric_limits<u64>::max(), out) == std::unexpected(io::read_error::out_of_range));

    {
        struct current_directory {
            fs::path previous = fs::current_path();
            explicit current_directory(const fs::path& next) { fs::current_path(next); }
            ~current_directory() { fs::current_path(previous); }
        } cwd(root);
        const auto relative = fs::relative(root / "bytes.bin", fs::current_path());
        CHECK_FALSE(relative.is_absolute());
        auto by_relative = platform::open_file_source(relative);
        REQUIRE(by_relative);
        CHECK(read_range(**by_relative, 0, 10) == "0123456789");
    }

    auto pinned = platform::open_file_source(root / "bytes.bin");
    REQUIRE(pinned);
    fs::rename(root / "bytes.bin", root / "renamed.bin");
    CHECK(read_range(**pinned, 0, 10) == "0123456789");
    CHECK(platform::open_file_source(root / "bytes.bin") == std::unexpected(vfs_error::not_found));
    auto moved = platform::open_file_source(root / "renamed.bin");
    REQUIRE(moved);
    CHECK(read_range(**moved, 0, 10) == "0123456789");

    auto replaced = platform::open_file_source(root / "renamed.bin");
    REQUIRE(replaced);
    platform::replace_file(root / "renamed.bin", "replacement");
    CHECK(read_range(**replaced, 0, 10) == "0123456789");
    auto fresh = platform::open_file_source(root / "renamed.bin");
    REQUIRE(fresh);
    CHECK(read_range(**fresh, 0, 11) == "replacement");

    auto truncated = platform::open_file_source(root / "renamed.bin");
    REQUIRE(truncated);
    fs::resize_file(root / "renamed.bin", 4);
    CHECK(read_range(**truncated, 0, 11) == "<error>");

    fs::create_directories(root / "dir");
    CHECK(platform::open_file_source(root / "dir") == std::unexpected(vfs_error::denied));
    CHECK(platform::open_file_source(root / "missing.bin") == std::unexpected(vfs_error::not_found));
#if !defined(_WIN32)
    ::mkfifo((root / "fifo").c_str(), 0600);
    CHECK(platform::open_file_source(root / "fifo") == std::unexpected(vfs_error::denied));
    fs::create_symlink(root / "renamed.bin", root / "link.bin");
    CHECK(platform::open_file_source(root / "link.bin") == std::unexpected(vfs_error::denied));
#else
    CHECK(platform::open_file_source(fs::path(L"NUL")) == std::unexpected(vfs_error::denied));
    CHECK(platform::open_file_source(fs::path(L"\\\\.\\NUL")) == std::unexpected(vfs_error::denied));
    std::error_code error;
    fs::create_symlink(root / "renamed.bin", root / "link.bin", error);
    if (!error) CHECK(platform::open_file_source(root / "link.bin") == std::unexpected(vfs_error::denied));
#endif
}

void test_unicode_names(const fs::path& root) {
    const fs::path folder = fs::path(u8"caf\u00e9");
    const fs::path filename = fs::path(u8"\u65e5\u672c\u8a9e.TXT");
    const std::string virtual_folder = "caf\xc3\xa9";
    const std::string virtual_name = "\xe6\x97\xa5\xe6\x9c\xac\xe8\xaa\x9e.txt";
    const fs::path path = root / folder / filename;
    fs::create_directories(path.parent_path());
    platform::replace_file(path, "unicode");
    CHECK(platform::read_file(path, 7) == "unicode");

    auto mount = platform::make_directory_mount(root);
    REQUIRE(mount);
    io::vfs table;
    table.add(*mount);
    CHECK(read_all(table, virtual_folder + "/" + virtual_name) == "unicode");
    CHECK(lists(table.list(virtual_folder), {{virtual_name, false}}));

    auto pinned = platform::open_file_source(path);
    REQUIRE(pinned);
    const fs::path moved = root / folder / fs::path(u8"renamed-\u65e5\u672c\u8a9e.txt");
    fs::rename(path, moved);
    CHECK(read_range(**pinned, 0, 7) == "unicode");
    CHECK(platform::open_file_source(path) == std::unexpected(vfs_error::not_found));
    auto reopened = platform::open_file_source(moved);
    REQUIRE(reopened);
    CHECK(read_range(**reopened, 0, 7) == "unicode");
}

void test_parallel_reads(const fs::path& root) {
    std::string payload(4096, '\0');
    for (usize i = 0; i < payload.size(); ++i) payload[i] = static_cast<char>((i * 131 + 7) & 0xff);
    write(root / "parallel.bin", payload);

    auto mount = platform::make_directory_mount(root);
    REQUIRE(mount);
    auto source = platform::open_file_source(root / "parallel.bin");
    REQUIRE(source);

    constexpr usize workers = 4;
    constexpr usize rounds = 100;
    std::latch start{1};
    std::array<bool, workers> passed{};
    std::vector<std::thread> threads;
    threads.reserve(workers);
    for (usize worker = 0; worker < workers; ++worker) {
        threads.emplace_back([&, worker] {
            bool good = true;
            start.wait();
            for (usize round = 0; round < rounds && good; ++round) {
                const u64 offset = (worker * 509 + round * 97) % (payload.size() - 64);
                const usize length = 1 + ((worker * 31 + round * 13) % 64);
                const std::string_view expected = std::string_view(payload).substr(static_cast<usize>(offset), length);
                std::string direct(length, '\0');
                const auto got = (*source)->read_at(offset, std::as_writable_bytes(std::span(direct)));
                good = got && *got == length && direct == expected;
                if (!good) break;

                auto opened = (*mount)->open("parallel.bin");
                if (!opened) {
                    good = false;
                    break;
                }
                std::string via_mount(length, '\0');
                const auto read = (*opened)->read_at(offset, std::as_writable_bytes(std::span(via_mount)));
                good = read && *read == length && via_mount == direct;
            }
            passed[worker] = good;
        });
    }
    start.count_down();
    for (auto& thread : threads) thread.join();
    for (const bool result : passed) CHECK(result);
}

void test_truncated_file(const fs::path& root) {
    write(root / "shrink/f", "0123456789");
    auto mount = platform::make_directory_mount(root / "shrink");
    REQUIRE(mount);
    auto source = (*mount)->open("f");
    REQUIRE(source);
    fs::resize_file(root / "shrink/f", 4);
    std::array<std::byte, 10> out{};
    CHECK((*source)->read_at(0, out) == std::unexpected(io::read_error::source_failed));
    CHECK((*source)->read_at(0, std::span(out).first(4)) == 4u);
}
} // namespace

TEST_CASE("foundation_host_directory_mount") {
    const fixtures::TemporaryDirectory temporary;
    const auto root = temporary.path();
    test_reads_and_overlay(root / "overlay");
    test_links_and_special_files(root / "links");
    test_rejected_trees(root / "rejected");
    test_open_file_source(root / "source");
    test_unicode_names(root / "unicode");
    test_parallel_reads(root / "parallel");
    test_truncated_file(root / "truncated");
}
