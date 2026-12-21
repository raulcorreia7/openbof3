#include <foundation/host/directory_mount.hpp>
#include <foundation/host/files.hpp>

#include <array>
#include <cstdint>
#include <doctest/doctest.h>
#include <fstream>
#include <span>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

namespace {
namespace fs = std::filesystem;
using namespace foundation;
using io::vfs_error;

void write(const fs::path& path, std::string_view text) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary) << text;
}

std::string read_all(const io::vfs& table, std::string_view path) {
    auto source = table.open(path);
    if (!source) return "<error>";
    std::string out(static_cast<std::size_t>((*source)->size()), '\0');
    const auto count = (*source)->read_at(0, std::as_writable_bytes(std::span(out)));
    return count && *count == out.size() ? out : "<short>";
}

std::string read_range(const io::byte_source& source, std::uint64_t offset, std::size_t count) {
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
    auto base = host::make_directory_mount(root / "base");
    auto mod = host::make_directory_mount(root / "mod");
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

void test_links_and_special_files(const fs::path& root) {
    write(root / "secret", "outside");
    write(root / "tree/inside", "inside");
    write(root / "tree/real/x", "x");
    fs::create_symlink(root / "secret", root / "tree/link");
    fs::create_directory_symlink(root, root / "tree/up");
    ::mkfifo((root / "tree/pipe").c_str(), 0600);

    auto tree = host::make_directory_mount(root / "tree");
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

void test_rejected_trees(const fs::path& root) {
    write(root / "case/A.BIN", "1");
    write(root / "case/a.bin", "2");
    CHECK(host::make_directory_mount(root / "case") == std::unexpected(vfs_error::ambiguous));
    write(root / "colon/a:b", "1");
    CHECK(host::make_directory_mount(root / "colon") == std::unexpected(vfs_error::invalid_path));
    write(root / "many/a", "1");
    write(root / "many/b", "2");
    CHECK(host::make_directory_mount(root / "many", {.max_files = 1}) == std::unexpected(vfs_error::too_large));
    write(root / "deep/1/2/3/f", "1");
    CHECK(host::make_directory_mount(root / "deep", {.max_depth = 2}) == std::unexpected(vfs_error::too_large));
    CHECK(host::make_directory_mount(root / "deep", {.max_depth = 3}).has_value());
    CHECK(host::make_directory_mount(root / "missing") == std::unexpected(vfs_error::not_found));
    CHECK(host::make_directory_mount(root / "many/a") == std::unexpected(vfs_error::denied));
}

void test_open_file_source(const fs::path& root) {
    write(root / "bytes.bin", "0123456789");

    auto source = host::open_file_source(root / "bytes.bin");
    REQUIRE(source);
    CHECK((*source)->size() == 10);
    std::array<std::byte, 4> out{};
    CHECK(read_range(**source, 0, 4) == "0123");
    CHECK(read_range(**source, 8, 4) == "89");
    CHECK(read_range(**source, 10, 4).empty());
    CHECK((**source).read_at(10, out) == 0u);
    CHECK((**source).read_at(11, out) == std::unexpected(io::read_error::out_of_range));

    const auto relative = fs::relative(root / "bytes.bin", fs::current_path());
    CHECK_FALSE(relative.is_absolute());
    auto by_relative = host::open_file_source(relative);
    REQUIRE(by_relative);
    CHECK(read_range(**by_relative, 0, 10) == "0123456789");

    auto pinned = host::open_file_source(root / "bytes.bin");
    REQUIRE(pinned);
    fs::rename(root / "bytes.bin", root / "renamed.bin");
    CHECK(read_range(**pinned, 0, 10) == "0123456789");
    CHECK(host::open_file_source(root / "bytes.bin") == std::unexpected(vfs_error::not_found));
    auto moved = host::open_file_source(root / "renamed.bin");
    REQUIRE(moved);
    CHECK(read_range(**moved, 0, 10) == "0123456789");

    auto replaced = host::open_file_source(root / "renamed.bin");
    REQUIRE(replaced);
    host::replace_file(root / "renamed.bin", "replacement");
    CHECK(read_range(**replaced, 0, 10) == "0123456789");
    auto fresh = host::open_file_source(root / "renamed.bin");
    REQUIRE(fresh);
    CHECK(read_range(**fresh, 0, 11) == "replacement");

    auto truncated = host::open_file_source(root / "renamed.bin");
    REQUIRE(truncated);
    fs::resize_file(root / "renamed.bin", 4);
    CHECK(read_range(**truncated, 0, 11) == "<error>");

    fs::create_directories(root / "dir");
    CHECK(host::open_file_source(root / "dir") == std::unexpected(vfs_error::denied));
    CHECK(host::open_file_source(root / "missing.bin") == std::unexpected(vfs_error::not_found));
    ::mkfifo((root / "fifo").c_str(), 0600);
    CHECK(host::open_file_source(root / "fifo") == std::unexpected(vfs_error::denied));
    fs::create_symlink(root / "renamed.bin", root / "link.bin");
    CHECK(host::open_file_source(root / "link.bin") == std::unexpected(vfs_error::denied));
}

void test_truncated_file(const fs::path& root) {
    write(root / "shrink/f", "0123456789");
    auto mount = host::make_directory_mount(root / "shrink");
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

    const auto root = fs::temp_directory_path() / ("directory-mount-" + std::to_string(::getpid()));
    fs::remove_all(root);
    fs::create_directories(root);
    test_reads_and_overlay(root / "overlay");
    test_links_and_special_files(root / "links");
    test_rejected_trees(root / "rejected");
    test_open_file_source(root / "source");
    test_truncated_file(root / "truncated");
    fs::remove_all(root);
}
