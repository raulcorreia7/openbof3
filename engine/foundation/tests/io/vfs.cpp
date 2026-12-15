#include <foundation/io/vfs.hpp>

#include <doctest/doctest.h>

#include <array>
#include <stdexcept>
#include <limits>
#include <string>
#include <vector>

namespace {
using namespace foundation::io;

std::vector<std::byte> text(std::string_view value) {
    std::vector<std::byte> bytes(value.size());
    for (std::size_t i = 0; i < value.size(); ++i) bytes[i] = static_cast<std::byte>(value[i]);
    return bytes;
}

std::shared_ptr<const mount> memory(std::vector<named_bytes> files) {
    auto made = make_memory_mount(std::move(files));
    if (!made) throw std::logic_error("test mount rejected");
    return *made;
}

std::string read_all(const vfs& table, std::string_view path) {
    auto source = table.open(path);
    if (!source) return "<error>";
    std::string out(static_cast<std::size_t>((*source)->size()), '\0');
    const auto count = (*source)->read_at(0, std::as_writable_bytes(std::span(out)));
    return count && *count == out.size() ? out : "<short>";
}

bool lists(const std::expected<std::vector<dir_entry>, vfs_error>& actual, const std::vector<dir_entry>& wanted) {
    return actual.has_value() && *actual == wanted;
}

// A mount whose backing data is broken, to prove errors are not mistaken for absent files.
class broken_mount final : public mount {
public:
    std::expected<entry_info, vfs_error> stat(std::string_view) const override { return std::unexpected(vfs_error::corrupt); }
    std::expected<std::unique_ptr<byte_source>, vfs_error> open(std::string_view) const override {
        return std::unexpected(vfs_error::corrupt);
    }
    std::expected<std::vector<dir_entry>, vfs_error> list(std::string_view) const override {
        return std::unexpected(vfs_error::corrupt);
    }
};

void test_memory_mount_names() {
    CHECK(make_memory_mount({{"BIN/A.DAT;1", text("a")}, {"bin/a.dat", text("b")}}) == std::unexpected(vfs_error::ambiguous));
    CHECK(make_memory_mount({{"bin", text("a")}, {"bin/a.dat", text("b")}}) == std::unexpected(vfs_error::ambiguous));
    CHECK(make_memory_mount({{"../a", text("a")}}) == std::unexpected(vfs_error::invalid_path));
    CHECK(make_memory_mount({}).has_value());
}

void test_shadowing_and_removal() {
    vfs table;
    const auto base = table.add(memory({{"BIN/A.DAT", text("base-a")}, {"bin/b.dat", text("base-b")}}));
    const auto mod = table.add(memory({{"bin/a.dat", text("mod-a")}}));

    CHECK(read_all(table, "Bin\\A.DAT;1") == "mod-a");
    CHECK(read_all(table, "bin/b.dat") == "base-b");
    CHECK(table.resolve("bin/a.dat")->mount == mod);
    CHECK(table.stat("bin/a.dat")->size == 5);
    CHECK(table.stat("bin/c.dat") == std::unexpected(vfs_error::not_found));
    CHECK(table.stat("../bin/a.dat") == std::unexpected(vfs_error::invalid_path));

    const vfs snapshot = table;
    CHECK(table.remove(mod));
    CHECK(!table.remove(mod));
    CHECK(read_all(table, "bin/a.dat") == "base-a");
    CHECK(read_all(snapshot, "bin/a.dat") == "mod-a");
    CHECK(table.resolve("bin/a.dat")->mount == base);
}

void test_priorities() {
    vfs table;
    const auto high = table.add(memory({{"x", text("high")}}), 10);
    table.add(memory({{"x", text("later-but-low")}}), 5);
    CHECK(read_all(table, "x") == "high");

    table.add(memory({{"x", text("rival")}}), 10);
    CHECK(table.resolve("x") == std::unexpected(vfs_error::ambiguous));
    CHECK(table.open("x") == std::unexpected(vfs_error::ambiguous));

    table.add(memory({{"x", text("top")}}), 11);
    CHECK(read_all(table, "x") == "top");
    CHECK(table.remove(high));

    vfs errors;
    errors.add(memory({{"x", text("base")}}), 0);
    errors.add(std::make_shared<const broken_mount>(), 1);
    CHECK(errors.stat("x") == std::unexpected(vfs_error::corrupt));
    CHECK(errors.list("") == std::unexpected(vfs_error::corrupt));
}

void test_read_range() {
    vfs table;
    table.add(memory({{"f", text("0123456789")}}));
    std::array<std::byte, 4> out{};
    CHECK((table.read_range("f", 2, out) == 4u && out[0] == std::byte{'2'} && out[3] == std::byte{'5'}));
    CHECK((table.read_range("f", 8, out) == 2u && out[1] == std::byte{'9'}));
    CHECK(table.read_range("f", 10, out) == 0u);
    CHECK(table.read_range("f", 11, out) == std::unexpected(vfs_error::out_of_range));
    CHECK(table.read_range("g", 0, out) == std::unexpected(vfs_error::not_found));
}

void test_list() {
    vfs table;
    table.add(memory({{"bin/a.dat", text("1")}, {"bin/sub/c", text("2")}, {"top", text("3")}}));
    table.add(memory({{"bin/b.dat", text("4")}, {"bin/sub", text("5")}}));

    CHECK(lists(table.list("BIN/"), {{"a.dat", false}, {"b.dat", false}, {"sub", false}}));
    CHECK(lists(table.list(""), {{"bin", true}, {"top", false}}));
    // The higher mount's file "bin/sub" hides the lower directory of that name.
    CHECK(table.list("bin/sub") == std::unexpected(vfs_error::not_found));
    CHECK(table.stat("bin/sub/c") == std::unexpected(vfs_error::not_found));
    CHECK(table.stat("bin")->directory);
    CHECK(table.list("none") == std::unexpected(vfs_error::not_found));
    CHECK(table.list("top") == std::unexpected(vfs_error::not_found));
    CHECK(table.list("/") == std::unexpected(vfs_error::invalid_path));
    CHECK(lists(vfs().list(""), {}));
}

void test_slice_mount() {
    const memory_source archive{text("HEADERalphabeta")};
    CHECK(make_slice_mount(archive, {{"a", 10, 6}}) == std::unexpected(vfs_error::corrupt));
    CHECK(make_slice_mount(archive, {{"a", ~0ULL, 2}}) == std::unexpected(vfs_error::corrupt));
    auto entries = make_slice_mount(archive, {{"ENTRY/ALPHA", 6, 5}, {"entry/beta", 11, 4}, {"empty", 15, 0}});
    CHECK(entries.has_value());
    vfs table;
    table.add(*entries);
    CHECK(read_all(table, "entry/alpha") == "alpha");
    CHECK(read_all(table, "entry/beta") == "beta");
    CHECK(table.stat("empty")->size == 0);
    std::array<std::byte, 8> out{};
    CHECK((table.read_range("entry/beta", 1, out) == 3u && out[0] == std::byte{'e'}));
}
}

void test_open_outlives_mount() {
    std::weak_ptr<const mount> watch;
    std::unique_ptr<byte_source> source;
    {
        vfs table;
        auto provider = memory({{"f", text("kept alive")}});
        watch = provider;
        const auto id = table.add(std::move(provider));
        const vfs copy = table;
        auto opened = copy.open("f");
        CHECK(opened.has_value());
        if (opened) source = std::move(*opened);
        table.remove(id);
    }
    CHECK(!watch.expired());
    std::array<std::byte, 4> out{};
    CHECK((source && source->read_at(5, out) == 4u && out[0] == std::byte{'a'} && out[3] == std::byte{'v'}));
    source.reset();
    CHECK(watch.expired());
}

void test_priority_exhaustion() {
    vfs table;
    table.add(memory({{"x", text("max")}}), std::numeric_limits<std::int32_t>::max());
    const auto second = table.add(memory({{"x", text("auto-1")}}));
    CHECK(table.resolve("x")->mount == second);
    const auto third = table.add(memory({{"x", text("auto-2")}}));
    CHECK((table.resolve("x")->mount == third && read_all(table, "x") == "auto-2"));
}

void test_kind_conflicts() {
    for (const bool file_first : {true, false}) {
        vfs table;
        auto file = memory({{"x", text("file")}});
        auto dir = memory({{"x/y", text("child")}});
        table.add(file_first ? file : dir, 1);
        table.add(file_first ? dir : file, 1);
        CHECK(table.list("") == std::unexpected(vfs_error::ambiguous));
        CHECK(table.resolve("x") == std::unexpected(vfs_error::ambiguous));
        CHECK(table.resolve("x/y") == std::unexpected(vfs_error::ambiguous));
        CHECK(table.open("x/y") == std::unexpected(vfs_error::ambiguous));
    }

    vfs file_over_dir;
    file_over_dir.add(memory({{"x/y", text("child")}, {"z", text("z")}}), 0);
    file_over_dir.add(memory({{"x", text("file")}}), 1);
    CHECK(read_all(file_over_dir, "x") == "file");
    CHECK(file_over_dir.open("x/y") == std::unexpected(vfs_error::not_found));
    CHECK(file_over_dir.list("x") == std::unexpected(vfs_error::not_found));
    CHECK(lists(file_over_dir.list(""), {{"x", false}, {"z", false}}));

    vfs dir_over_file;
    dir_over_file.add(memory({{"x", text("file")}}), 0);
    dir_over_file.add(memory({{"x/y", text("child")}}), 1);
    CHECK(dir_over_file.stat("x")->directory);
    CHECK(dir_over_file.open("x") == std::unexpected(vfs_error::not_found));
    CHECK(read_all(dir_over_file, "x/y") == "child");
    CHECK(lists(dir_over_file.list(""), {{"x", true}}));

    // A file in a middle level cuts the directory off from the levels below it.
    vfs barrier;
    barrier.add(memory({{"d/b", text("low")}}), 1);
    barrier.add(memory({{"d", text("middle")}}), 2);
    barrier.add(memory({{"d/a", text("high")}}), 3);
    CHECK(lists(barrier.list("d"), {{"a", false}}));
    CHECK(barrier.open("d/b") == std::unexpected(vfs_error::not_found));
    CHECK(read_all(barrier, "d/a") == "high");

    // A conflict wholly hidden by a higher file does not break the listing, and returns when it is removed.
    for (const bool file_first : {true, false}) {
        vfs hidden;
        auto file = memory({{"x", text("file")}});
        auto dir = memory({{"x/y", text("child")}, {"w", text("w")}});
        hidden.add(file_first ? file : dir, 1);
        hidden.add(file_first ? dir : file, 1);
        const auto top = hidden.add(memory({{"x", text("top")}}), 2);
        CHECK(lists(hidden.list(""), {{"w", false}, {"x", false}}));
        CHECK(read_all(hidden, "x") == "top");
        CHECK(hidden.open("x/y") == std::unexpected(vfs_error::not_found));
        hidden.remove(top);
        CHECK(hidden.list("") == std::unexpected(vfs_error::ambiguous));
    }

    // Directories of one name merge across mounts of a level.
    vfs merged;
    merged.add(memory({{"d/a", text("1")}}), 1);
    merged.add(memory({{"d/b", text("2")}}), 1);
    CHECK(lists(merged.list("d"), {{"a", false}, {"b", false}}));
    CHECK(merged.stat("d")->directory);
}

void test_overlaps() {
    vfs table;
    const auto base = table.add(memory({{"a", text("1")}, {"b/x", text("2")}, {"c", text("3")}, {"only", text("4")}}), 0);
    const auto mod = table.add(memory({{"a", text("5")}, {"c/y", text("6")}}), 1);
    table.add(memory({{"b", text("7")}}), 2); // its own "b" has one holder that wins: not listed, like "only"
    const auto left = table.add(memory({{"t", text("8")}}), 3);
    const auto right = table.add(memory({{"t", text("9")}}), 3);
    using overlap = vfs::overlap;
    const std::vector<overlap> wanted{
        {"a", {mod, base}, mod},                                          // plain override
        {"b/x", {base}, std::unexpected(vfs_error::not_found)},          // hidden under a higher file
        {"c", {base}, mod},                                               // replaced by a higher directory
        {"t", {left, right}, std::unexpected(vfs_error::ambiguous)},     // one level, two files
    };
    const auto report = table.overlaps();
    CHECK((report && *report == wanted));
}

TEST_CASE("foundation_io_vfs") {

    test_overlaps();
    test_open_outlives_mount();
    test_priority_exhaustion();
    test_kind_conflicts();
    test_memory_mount_names();
    test_shadowing_and_removal();
    test_priorities();
    test_read_range();
    test_list();
    test_slice_mount();
}

TEST_CASE("foundation_io_vfs: incremental_directory_dedup") {
    std::vector<memory_file> files;
    files.reserve(100u);
    for (int i = 0; i < 100; ++i) {
        files.push_back({"deep/a/b/c/file_" + std::to_string(i) + ".txt", text("ok")});
    }
    auto m = make_memory_mount(std::move(files));
    REQUIRE(m.has_value());
    vfs table;
    table.add(*m);
    const auto root_entries = table.list("");
    REQUIRE(root_entries.has_value());
    CHECK(root_entries->size() == 1u);
    CHECK((*root_entries)[0].name == "deep");
    CHECK((*root_entries)[0].directory);
    const auto leaf_entries = table.list("deep/a/b/c");
    REQUIRE(leaf_entries.has_value());
    CHECK(leaf_entries->size() == 100u);
}
