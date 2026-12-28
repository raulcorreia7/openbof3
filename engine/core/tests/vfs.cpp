#include <engine/core/vfs/packages.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <algorithm>
#include <array>
#include <doctest/doctest.h>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace io;
using namespace core;

std::vector<std::byte> Text(std::string_view value) {
    std::vector<std::byte> bytes(value.size());
    for (usize i = 0; i < value.size(); ++i) bytes[i] = static_cast<std::byte>(value[i]);
    return bytes;
}

std::shared_ptr<const Mount> Memory(std::vector<NamedBytes> files) {
    auto made = MakeMemoryMount(std::move(files));
    if (!made) throw std::logic_error("test mount rejected");
    return *made;
}

std::string ReadAll(const Vfs& table, std::string_view path) {
    auto source = table.Open(path);
    if (!source) return "<error>";
    std::string out(static_cast<usize>((*source)->size()), '\0');
    const auto count = (*source)->ReadAt(0, std::as_writable_bytes(std::span(out)));
    return count && *count == out.size() ? out : "<short>";
}

bool Lists(const std::expected<std::vector<DirEntry>, VfsError>& actual, const std::vector<DirEntry>& wanted) {
    return actual.has_value() && *actual == wanted;
}

// A mount whose backing data is broken, to prove errors are not mistaken for absent files.
class BrokenMount final : public Mount {
public:
    std::expected<EntryInfo, VfsError> Stat(std::string_view) const override {
        return std::unexpected(VfsError::Corrupt);
    }
    std::expected<std::unique_ptr<ByteSource>, VfsError> Open(std::string_view) const override {
        return std::unexpected(VfsError::Corrupt);
    }
    std::expected<std::vector<DirEntry>, VfsError> List(std::string_view) const override {
        return std::unexpected(VfsError::Corrupt);
    }
};

// A loose edit is replaced after lookup. A same-sized lower layer must not
// silently take its place in a candidate that is already being validated.
class VanishingMount final : public Mount {
public:
    mutable int lookups{};
    std::expected<EntryInfo, VfsError> Stat(std::string_view) const override {
        if (++lookups == 1) return EntryInfo{4, false};
        return std::unexpected(VfsError::NotFound);
    }
    std::expected<std::unique_ptr<ByteSource>, VfsError> Open(std::string_view) const override {
        return std::unexpected(VfsError::NotFound);
    }
    std::expected<std::vector<DirEntry>, VfsError> List(std::string_view) const override {
        return std::unexpected(VfsError::NotFound);
    }
};

TEST_CASE("mount lists complete paths in lexical order without reading files") {
    const auto source = Memory({{"data/z", {}}, {"data/a/b", {}}, {"data/a.txt", {}}, {"other", {}}});
    const std::vector<std::string> subtree{"data/a.txt", "data/a/b", "data/z"};
    CHECK(source->ListFiles("data") == subtree);
    auto all = subtree;
    all.emplace_back("other");
    CHECK(source->ListFiles() == all);
    CHECK(source->ListFiles("absent") == std::unexpected(VfsError::NotFound));
    CHECK(BrokenMount{}.ListFiles() == std::unexpected(VfsError::Corrupt));
}

TEST_CASE("foundation_io_vfs: bounded text reads retain the selected provider") {
    const auto files = Memory({{"scripts/main", Text(std::string_view("a\0b", 3))}, {"empty", {}}});
    CHECK(ReadText(*files, "scripts/main", 3) == std::string("a\0b", 3));
    CHECK(ReadText(*files, "scripts/main", 2) == std::unexpected(VfsError::TooLarge));
    CHECK(ReadText(*files, "scripts", 3) == std::unexpected(VfsError::InvalidPath));
    CHECK(ReadText(*files, "missing", 3) == std::unexpected(VfsError::NotFound));
    CHECK(ReadText(*files, "empty", 0) == "");
    Vfs table;
    table.Add(Memory({{"control.luau", Text("base")}}));
    const auto edited = std::make_shared<VanishingMount>();
    table.Add(edited);
    CHECK(ReadText(table, "control.luau", 4) == std::unexpected(VfsError::Io));
    CHECK(edited->lookups == 1);
    CHECK(ReadText(table, "control.luau", 4) == "base");
}

void TestMemoryMountNames() {
    CHECK(MakeMemoryMount({{"BIN/A.DAT;1", Text("a")}, {"bin/a.dat", Text("b")}}) ==
          std::unexpected(VfsError::Ambiguous));
    CHECK(MakeMemoryMount({{"bin", Text("a")}, {"bin/a.dat", Text("b")}}) == std::unexpected(VfsError::Ambiguous));
    CHECK(MakeMemoryMount({{"../a", Text("a")}}) == std::unexpected(VfsError::InvalidPath));
    CHECK(MakeMemoryMount({}).has_value());
}

void TestShadowingAndRemoval() {
    Vfs table;
    const auto base = table.Add(Memory({{"BIN/A.DAT", Text("base-a")}, {"bin/b.dat", Text("base-b")}}));
    const auto mod = table.Add(Memory({{"bin/a.dat", Text("mod-a")}}));

    CHECK(ReadAll(table, "Bin\\A.DAT;1") == "mod-a");
    CHECK(ReadAll(table, "bin/b.dat") == "base-b");
    CHECK(table.Resolve("bin/a.dat")->mount == mod);
    CHECK(table.Stat("bin/a.dat")->size == 5);
    CHECK(table.Stat("bin/c.dat") == std::unexpected(VfsError::NotFound));
    CHECK(table.Stat("../bin/a.dat") == std::unexpected(VfsError::InvalidPath));

    const Vfs snapshot = table;
    const auto selected = table.SelectFile("BIN/A.DAT;1");
    REQUIRE(selected.has_value());
    CHECK(table.Remove(mod));
    CHECK(!table.Remove(mod));
    CHECK(ReadAll(table, "bin/a.dat") == "base-a");
    CHECK(ReadAll(snapshot, "bin/a.dat") == "mod-a");
    auto old_file = selected->Open();
    REQUIRE(old_file.has_value());
    std::array<std::byte, 5> payload{};
    REQUIRE(ReadExact(**old_file, 0, payload).has_value());
    CHECK(std::ranges::equal(payload, Text("mod-a")));
    CHECK(table.Resolve("bin/a.dat")->mount == base);
}

void TestPriorities() {
    Vfs table;
    const auto high = table.Add(Memory({{"x", Text("high")}}), 10);
    table.Add(Memory({{"x", Text("later-but-low")}}), 5);
    CHECK(ReadAll(table, "x") == "high");

    table.Add(Memory({{"x", Text("rival")}}), 10);
    CHECK(table.Resolve("x") == std::unexpected(VfsError::Ambiguous));
    CHECK(table.Open("x") == std::unexpected(VfsError::Ambiguous));

    table.Add(Memory({{"x", Text("top")}}), 11);
    CHECK(ReadAll(table, "x") == "top");
    CHECK(table.Remove(high));

    Vfs errors;
    errors.Add(Memory({{"x", Text("base")}}), 0);
    errors.Add(std::make_shared<const BrokenMount>(), 1);
    CHECK(errors.Stat("x") == std::unexpected(VfsError::Corrupt));
    CHECK(errors.List("") == std::unexpected(VfsError::Corrupt));
}

void TestReadRange() {
    Vfs table;
    table.Add(Memory({{"f", Text("0123456789")}}));
    std::array<std::byte, 4> out{};
    CHECK((table.ReadRange("f", 2, out) == 4u && out[0] == std::byte{'2'} && out[3] == std::byte{'5'}));
    CHECK((table.ReadRange("f", 8, out) == 2u && out[1] == std::byte{'9'}));
    CHECK(table.ReadRange("f", 10, out) == 0u);
    CHECK(table.ReadRange("f", 11, out) == std::unexpected(VfsError::OutOfRange));
    CHECK(table.ReadRange("g", 0, out) == std::unexpected(VfsError::NotFound));
}

void TestList() {
    Vfs table;
    table.Add(Memory({{"bin/a.dat", Text("1")}, {"bin/sub/c", Text("2")}, {"top", Text("3")}}));
    table.Add(Memory({{"bin/b.dat", Text("4")}, {"bin/sub", Text("5")}}));

    CHECK(Lists(table.List("BIN/"), {{"a.dat", false}, {"b.dat", false}, {"sub", false}}));
    CHECK(Lists(table.List(""), {{"bin", true}, {"top", false}}));
    // The higher mount's file "bin/sub" hides the lower directory of that name.
    CHECK(table.List("bin/sub") == std::unexpected(VfsError::NotFound));
    CHECK(table.Stat("bin/sub/c") == std::unexpected(VfsError::NotFound));
    CHECK(table.Stat("bin")->directory);
    CHECK(table.List("none") == std::unexpected(VfsError::NotFound));
    CHECK(table.List("top") == std::unexpected(VfsError::NotFound));
    CHECK(table.List("/") == std::unexpected(VfsError::InvalidPath));
    CHECK(Lists(Vfs().List(""), {}));
}

void TestSliceMount() {
    const MemorySource archive{Text("HEADERalphabeta")};
    CHECK(MakeSliceMount(archive, {{"a", 10, 6}}) == std::unexpected(VfsError::Corrupt));
    CHECK(MakeSliceMount(archive, {{"a", ~0ULL, 2}}) == std::unexpected(VfsError::Corrupt));
    auto entries = MakeSliceMount(archive, {{"ENTRY/ALPHA", 6, 5}, {"entry/beta", 11, 4}, {"empty", 15, 0}});
    CHECK(entries.has_value());
    Vfs table;
    table.Add(*entries);
    CHECK(ReadAll(table, "entry/alpha") == "alpha");
    CHECK(ReadAll(table, "entry/beta") == "beta");
    CHECK(table.Stat("empty")->size == 0);
    std::array<std::byte, 8> out{};
    CHECK((table.ReadRange("entry/beta", 1, out) == 3u && out[0] == std::byte{'e'}));
}
} // namespace

void TestOpenOutlivesMount() {
    std::weak_ptr<const Mount> watch;
    std::unique_ptr<ByteSource> source;
    {
        Vfs table;
        auto provider = Memory({{"f", Text("kept alive")}});
        watch = provider;
        const auto id = table.Add(std::move(provider));
        const Vfs copy = table;
        auto opened = copy.Open("f");
        CHECK(opened.has_value());
        if (opened) source = std::move(*opened);
        table.Remove(id);
    }
    CHECK(!watch.expired());
    std::array<std::byte, 4> out{};
    CHECK((source && source->ReadAt(5, out) == 4u && out[0] == std::byte{'a'} && out[3] == std::byte{'v'}));
    source.reset();
    CHECK(watch.expired());
}

void TestPriorityExhaustion() {
    Vfs table;
    table.Add(Memory({{"x", Text("max")}}), std::numeric_limits<i32>::max());
    const auto second = table.Add(Memory({{"x", Text("auto-1")}}));
    CHECK(table.Resolve("x")->mount == second);
    const auto third = table.Add(Memory({{"x", Text("auto-2")}}));
    CHECK((table.Resolve("x")->mount == third && ReadAll(table, "x") == "auto-2"));
}

void TestKindConflicts() {
    for (const bool file_first : {true, false}) {
        Vfs table;
        auto file = Memory({{"x", Text("file")}});
        auto dir = Memory({{"x/y", Text("child")}});
        table.Add(file_first ? file : dir, 1);
        table.Add(file_first ? dir : file, 1);
        CHECK(table.List("") == std::unexpected(VfsError::Ambiguous));
        CHECK(table.Resolve("x") == std::unexpected(VfsError::Ambiguous));
        CHECK(table.Resolve("x/y") == std::unexpected(VfsError::Ambiguous));
        CHECK(table.Open("x/y") == std::unexpected(VfsError::Ambiguous));
    }

    Vfs file_over_dir;
    file_over_dir.Add(Memory({{"x/y", Text("child")}, {"z", Text("z")}}), 0);
    file_over_dir.Add(Memory({{"x", Text("file")}}), 1);
    CHECK(ReadAll(file_over_dir, "x") == "file");
    CHECK(file_over_dir.Open("x/y") == std::unexpected(VfsError::NotFound));
    CHECK(file_over_dir.List("x") == std::unexpected(VfsError::NotFound));
    CHECK(Lists(file_over_dir.List(""), {{"x", false}, {"z", false}}));

    Vfs dir_over_file;
    dir_over_file.Add(Memory({{"x", Text("file")}}), 0);
    dir_over_file.Add(Memory({{"x/y", Text("child")}}), 1);
    CHECK(dir_over_file.Stat("x")->directory);
    CHECK(dir_over_file.Open("x") == std::unexpected(VfsError::NotFound));
    CHECK(ReadAll(dir_over_file, "x/y") == "child");
    CHECK(Lists(dir_over_file.List(""), {{"x", true}}));

    // A file in a middle level cuts the directory off from the levels below it.
    Vfs barrier;
    barrier.Add(Memory({{"d/b", Text("low")}}), 1);
    barrier.Add(Memory({{"d", Text("middle")}}), 2);
    barrier.Add(Memory({{"d/a", Text("high")}}), 3);
    CHECK(Lists(barrier.List("d"), {{"a", false}}));
    CHECK(barrier.Open("d/b") == std::unexpected(VfsError::NotFound));
    CHECK(ReadAll(barrier, "d/a") == "high");

    // A conflict wholly hidden by a higher file does not break the listing, and returns when it is removed.
    for (const bool file_first : {true, false}) {
        Vfs hidden;
        auto file = Memory({{"x", Text("file")}});
        auto dir = Memory({{"x/y", Text("child")}, {"w", Text("w")}});
        hidden.Add(file_first ? file : dir, 1);
        hidden.Add(file_first ? dir : file, 1);
        const auto top = hidden.Add(Memory({{"x", Text("top")}}), 2);
        CHECK(Lists(hidden.List(""), {{"w", false}, {"x", false}}));
        CHECK(ReadAll(hidden, "x") == "top");
        CHECK(hidden.Open("x/y") == std::unexpected(VfsError::NotFound));
        hidden.Remove(top);
        CHECK(hidden.List("") == std::unexpected(VfsError::Ambiguous));
    }

    // Directories of one name merge across mounts of a level.
    Vfs merged;
    merged.Add(Memory({{"d/a", Text("1")}}), 1);
    merged.Add(Memory({{"d/b", Text("2")}}), 1);
    CHECK(Lists(merged.List("d"), {{"a", false}, {"b", false}}));
    CHECK(merged.Stat("d")->directory);
}

void TestOverlaps() {
    Vfs table;
    const auto base =
        table.Add(Memory({{"a", Text("1")}, {"b/x", Text("2")}, {"c", Text("3")}, {"only", Text("4")}}), 0);
    const auto mod = table.Add(Memory({{"a", Text("5")}, {"c/y", Text("6")}}), 1);
    table.Add(Memory({{"b", Text("7")}}), 2); // its own "b" has one holder that wins: not listed, like "only"
    const auto left = table.Add(Memory({{"t", Text("8")}}), 3);
    const auto right = table.Add(Memory({{"t", Text("9")}}), 3);
    using overlap = Vfs::Overlap;
    const std::vector<overlap> wanted{
        {"a", {mod, base}, mod},                                    // plain override
        {"b/x", {base}, std::unexpected(VfsError::NotFound)},       // hidden under a higher file
        {"c", {base}, mod},                                         // replaced by a higher directory
        {"t", {left, right}, std::unexpected(VfsError::Ambiguous)}, // one level, two files
    };
    const auto report = table.Overlaps();
    CHECK((report && *report == wanted));
}

TEST_CASE("foundation_io_vfs: presence follows the mount table") {
    Vfs files;
    CHECK(files.empty());
    const auto id = files.Add(Memory({{"empty", {}}}));
    CHECK_FALSE(files.empty());
    CHECK(files.Remove(id));
    CHECK(files.empty());
    const auto missing = files.Stat("empty");
    REQUIRE_FALSE(missing);
    CHECK(VfsErrorName(missing.error()) == "not found");
    CHECK(VfsErrorName(VfsError::Corrupt) == "corrupt");
}

TEST_CASE("foundation_io_vfs") {

    TestOverlaps();
    TestOpenOutlivesMount();
    TestPriorityExhaustion();
    TestKindConflicts();
    TestMemoryMountNames();
    TestShadowingAndRemoval();
    TestPriorities();
    TestReadRange();
    TestList();
    TestSliceMount();
}

TEST_CASE("foundation_io_vfs: incremental_directory_dedup") {
    std::vector<NamedBytes> files;
    files.reserve(100u);
    for (int i = 0; i < 100; ++i) {
        files.push_back({"deep/a/b/c/file_" + std::to_string(i) + ".txt", Text("ok")});
    }
    auto m = MakeMemoryMount(std::move(files));
    REQUIRE(m.has_value());
    Vfs table;
    table.Add(*m);
    const auto root_entries = table.List("");
    REQUIRE(root_entries.has_value());
    CHECK(root_entries->size() == 1u);
    CHECK((*root_entries)[0].name == "deep");
    CHECK((*root_entries)[0].directory);
    const auto leaf_entries = table.List("deep/a/b/c");
    REQUIRE(leaf_entries.has_value());
    CHECK(leaf_entries->size() == 100u);

    // Binary-search prefix & subtree skipping handles ASCII neighbors around '/' ('-', '.', '0', '_').
    auto edge = MakeMemoryMount({
        {"a-1", Text("1")},
        {"a.txt", Text("2")},
        {"a/sub/deep/f1", Text("3")},
        {"a/sub/deep/f2", Text("4")},
        {"a/top", Text("5")},
        {"a0", Text("6")},
        {"a_2", Text("7")},
    });
    REQUIRE(edge.has_value());
    Vfs edge_vfs;
    edge_vfs.Add(*edge);
    CHECK(Lists(edge_vfs.List(""), {{"a", true}, {"a-1", false}, {"a.txt", false}, {"a0", false}, {"a_2", false}}));
    CHECK(Lists(edge_vfs.List("a"), {{"sub", true}, {"top", false}}));
    CHECK(Lists(edge_vfs.List("a/sub"), {{"deep", true}}));
    CHECK(Lists(edge_vfs.List("a/sub/deep"), {{"f1", false}, {"f2", false}}));
}

TEST_CASE("foundation_io_vfs: aliases_override_isolation_priorities_leases_and_validation") {
    // 1. Exact logical override replaces only one asset without affecting siblings sharing canonical bytes.
    {
        Vfs table;
        auto pack =
            Memory({{"assets/sprites/bank_a/s0.png", Text("CANON_BYTES")}, {"assets/other.txt", Text("OTHER")}});
        auto aliased = MakeAliasedMount(pack, {
                                                  {R"(Assets\Sprites\Bank_B\S0.PNG;1)", "assets/sprites/bank_a/s0.png"},
                                                  {"assets/sprites/bank_c/s0.png", "assets/sprites/bank_a/s0.png"},
                                              });
        REQUIRE(aliased.has_value());
        const auto pack_id = table.Add(std::move(*aliased), 10);

        CHECK(ReadAll(table, "assets/sprites/bank_a/s0.png") == "CANON_BYTES");
        CHECK(ReadAll(table, "assets/sprites/bank_b/s0.png") == "CANON_BYTES");
        CHECK(ReadAll(table, "assets/sprites/bank_c/s0.png") == "CANON_BYTES");
        CHECK(Lists(table.List("assets/sprites"), {{"bank_a", true}, {"bank_b", true}, {"bank_c", true}}));
        CHECK(Lists(table.List("assets/sprites/bank_b"), {{"s0.png", false}}));

        // Loose override of one aliased path replaces only that path.
        const auto loose_b = table.Add(Memory({{"assets/sprites/bank_b/s0.png", Text("LOOSE_B")}}), 50);
        CHECK(ReadAll(table, "assets/sprites/bank_b/s0.png") == "LOOSE_B");
        CHECK(ReadAll(table, "assets/sprites/bank_a/s0.png") == "CANON_BYTES");
        CHECK(ReadAll(table, "assets/sprites/bank_c/s0.png") == "CANON_BYTES");
        CHECK(table.Resolve("assets/sprites/bank_b/s0.png")->mount == loose_b);
        const auto overlaps = table.Overlaps();
        REQUIRE((overlaps.has_value() && overlaps->size() == 1u));
        CHECK((*overlaps)[0].path == "assets/sprites/bank_b/s0.png");
        CHECK((*overlaps)[0].winner == loose_b);

        // Snapshot keeps loose override; removal falls back cleanly to the aliased pack.
        const Vfs snap = table;
        REQUIRE(table.Remove(loose_b));
        CHECK(ReadAll(table, "assets/sprites/bank_b/s0.png") == "CANON_BYTES");
        CHECK(table.Resolve("assets/sprites/bank_b/s0.png")->mount == pack_id);
        CHECK(ReadAll(snap, "assets/sprites/bank_b/s0.png") == "LOOSE_B");

        // Loose override of the CANONICAL path replaces only the canonical asset; aliased siblings stay untouched.
        const auto loose_a = table.Add(Memory({{"assets/sprites/bank_a/s0.png", Text("LOOSE_A")}}), 50);
        CHECK(ReadAll(table, "assets/sprites/bank_a/s0.png") == "LOOSE_A");
        CHECK(ReadAll(table, "assets/sprites/bank_b/s0.png") == "CANON_BYTES");
        CHECK(ReadAll(table, "assets/sprites/bank_c/s0.png") == "CANON_BYTES");
        REQUIRE(table.Remove(loose_a));
        CHECK(ReadAll(table, "assets/sprites/bank_a/s0.png") == "CANON_BYTES");
    }

    // 2. Exact path inside the same mount wins before the mount's own alias (e.g. loose mirror edited in place).
    {
        Vfs table;
        auto mirror = Memory({{"a.png", Text("CANON")}, {"b.png", Text("EDITED_B")}});
        auto aliased = MakeAliasedMount(std::move(mirror), {{"b.png", "a.png"}, {"c.png", "a.png"}});
        REQUIRE(aliased.has_value());
        table.Add(std::move(*aliased), 10);
        CHECK(ReadAll(table, "a.png") == "CANON");
        CHECK(ReadAll(table, "b.png") == "EDITED_B");
        CHECK(ReadAll(table, "c.png") == "CANON");
        CHECK(Lists(table.List(""), {{"a.png", false}, {"b.png", false}, {"c.png", false}}));
    }

    // 3. Priorities preserved: higher-priority aliased pack beats lower-priority base, and same-priority conflicts are
    // ambiguous; removing the higher aliased pack restores the base cleanly.
    {
        Vfs table;
        const auto base = table.Add(Memory({{"a.png", Text("BASE_A")}, {"b.png", Text("BASE_B")}}), 10);
        auto remaster_mount = MakeAliasedMount(Memory({{"a.png", Text("REM_AB")}}), {{"b.png", "a.png"}});
        REQUIRE(remaster_mount.has_value());
        const auto remaster = table.Add(std::move(*remaster_mount), 40);
        CHECK(ReadAll(table, "b.png") == "REM_AB");
        CHECK(table.Resolve("b.png")->mount == remaster);

        const auto rival = table.Add(Memory({{"b.png", Text("RIVAL_B")}}), 40);
        CHECK(table.Resolve("b.png") == std::unexpected(VfsError::Ambiguous));
        CHECK(table.Open("b.png") == std::unexpected(VfsError::Ambiguous));
        REQUIRE(table.Remove(rival));
        CHECK(ReadAll(table, "b.png") == "REM_AB");

        REQUIRE(table.Remove(remaster));
        CHECK(ReadAll(table, "b.png") == "BASE_B");
        CHECK(table.Resolve("b.png")->mount == base);
    }

    // 4. Leases preserved: byte_source opened through an alias keeps backing mount alive after removal and destruction.
    {
        std::weak_ptr<const Mount> backing_watch;
        std::unique_ptr<ByteSource> source;
        {
            Vfs table;
            auto backing = Memory({{"canon.bin", Text("LEASED_DATA")}});
            backing_watch = backing;
            auto aliased = MakeAliasedMount(std::move(backing), {{"alias.bin", "canon.bin"}});
            REQUIRE(aliased.has_value());
            const auto id = table.Add(std::move(*aliased), 10);
            auto opened = table.Open("alias.bin");
            REQUIRE(opened.has_value());
            source = std::move(*opened);
            REQUIRE(table.Remove(id));
        }
        CHECK(!backing_watch.expired());
        std::array<std::byte, 6> out{};
        CHECK((source->ReadAt(0, out) == 6u && out[0] == std::byte{'L'} && out[5] == std::byte{'D'}));
        source.reset();
        CHECK(backing_watch.expired());
    }

    // 5. Reject invalid paths, ambiguity, cycles, and missing/directory targets before mounting.
    {
        Vfs table;
        auto backing = Memory({{"a.png", Text("A")}, {"dir/sub.png", Text("S")}});

        // Invalid paths
        CHECK(MakeAliasedMount(nullptr, {{"b.png", "a.png"}}) == std::unexpected(VfsError::Corrupt));
        CHECK(MakeAliasedMount(backing, {{"../escape.png", "a.png"}}) == std::unexpected(VfsError::InvalidPath));
        CHECK(MakeAliasedMount(backing, {{"/abs.png", "a.png"}}) == std::unexpected(VfsError::InvalidPath));
        CHECK(MakeAliasedMount(backing, {{"", "a.png"}}) == std::unexpected(VfsError::InvalidPath));
        CHECK(MakeAliasedMount(backing, {{"b.png", "../a.png"}}) == std::unexpected(VfsError::InvalidPath));
        CHECK(MakeAliasedMount(backing, {{"b.png/", "a.png"}}) == std::unexpected(VfsError::InvalidPath));

        // Ambiguity (duplicate normalized keys, alias file/dir collisions, backing file/dir collisions)
        CHECK(MakeAliasedMount(backing, {{"B.PNG;1", "a.png"}, {"b.png", "a.png"}}) ==
              std::unexpected(VfsError::Ambiguous));
        CHECK(MakeAliasedMount(backing, {{"x", "a.png"}, {"x/y", "a.png"}}) == std::unexpected(VfsError::Ambiguous));
        CHECK(MakeAliasedMount(backing, {{"dir", "a.png"}}) == std::unexpected(VfsError::Ambiguous));
        CHECK(MakeAliasedMount(backing, {{"a.png/child.png", "a.png"}}) == std::unexpected(VfsError::Ambiguous));

        // Cycles (self, 2-cycle, 3-cycle) and missing/directory targets
        CHECK(MakeAliasedMount(backing, {{"a.png", "a.png"}}) == std::unexpected(VfsError::Corrupt));
        CHECK(MakeAliasedMount(backing, {{"x.png", "y.png"}, {"y.png", "x.png"}}) ==
              std::unexpected(VfsError::Corrupt));
        CHECK(MakeAliasedMount(backing, {{"x.png", "y.png"}, {"y.png", "z.png"}, {"z.png", "x.png"}}) ==
              std::unexpected(VfsError::Corrupt));
        CHECK(MakeAliasedMount(backing, {{"b.png", "missing.png"}}) == std::unexpected(VfsError::Corrupt));
        CHECK(MakeAliasedMount(backing, {{"b.png", "dir"}}) == std::unexpected(VfsError::Corrupt));

        // Empty aliases returns provider unchanged; valid acyclic chain resolves cleanly.
        const auto passthrough = MakeAliasedMount(backing, {});
        REQUIRE(passthrough.has_value());
        CHECK(passthrough->get() == backing.get());

        auto chain = MakeAliasedMount(backing, {{"c.png", "b.png"}, {"b.png", "a.png"}});
        REQUIRE(chain.has_value());
        table.Add(std::move(*chain), 20);
        CHECK(ReadAll(table, "c.png") == "A");
        CHECK(ReadAll(table, "b.png") == "A");
    }
}

TEST_CASE("foundation_io_vfs: unified PlanPackages optional_depends, replaces, and tie_break_rank") {
    std::vector<Package> pkgs;
    pkgs.push_back(
        Package{"mod.zeta", {1, 0, 0}, {{"core.base", {1, 0, 0}}}, {}, {}, {{"core.opt", {1, 2, 0}}}, {}, 2u});
    pkgs.push_back(Package{"core.opt", {1, 3, 0}, {{"core.base", {1, 0, 0}}}, {}, {}, {}, {}, 1u});
    pkgs.push_back(Package{"core.old_base", {1, 0, 0}, {}, {}, {}, {}, {}, 0u});
    pkgs.push_back(Package{"core.base", {1, 0, 0}, {}, {}, {}, {}, {"core.old_base", "core.base"}, 0u});
    pkgs.push_back(
        Package{"mod.alpha", {1, 0, 0}, {{"core.base", {1, 0, 0}}}, {}, {}, {{"absent.opt", {9, 0, 0}}}, {}, 2u});

    std::vector<std::string> replaced;
    const auto by_level = PlanPackages(pkgs, PackageOrder::ByLevel, &replaced);
    REQUIRE(by_level.has_value());
    REQUIRE(replaced.size() == 1u);
    CHECK(replaced[0] == "core.old_base");
    REQUIRE(by_level->size() == 4u);
    CHECK((*by_level)[0] == PlannedPackage{"core.base", 0u});
    // At level 1: core.opt (rank 1) precedes mod.alpha (rank 2) regardless of lexical order.
    CHECK((*by_level)[1] == PlannedPackage{"core.opt", 1u});
    CHECK((*by_level)[2] == PlannedPackage{"mod.alpha", 1u});
    // mod.zeta depends optionally on present core.opt, so it lands at level 2.
    CHECK((*by_level)[3] == PlannedPackage{"mod.zeta", 2u});

    // Optional dependency version failure is reported when the optional pack is present.
    std::vector<Package> too_old = pkgs;
    too_old[1].version = {1, 1, 0};
    const auto fail_opt = PlanPackages(too_old, PackageOrder::ByLevel);
    REQUIRE_FALSE(fail_opt.has_value());
    CHECK(fail_opt.error() == PackageProblem{PackageProblem::Kind::VersionTooOld, "mod.zeta", "core.opt"});

    // ByRequest honors optional_depends ordering while keeping caller tie-break order.
    std::vector<std::string> req_replaced;
    const auto by_req = PlanPackages(pkgs, PackageOrder::ByRequest, &req_replaced);
    REQUIRE(by_req.has_value());
    CHECK(req_replaced == std::vector<std::string>{"core.old_base"});
    REQUIRE(by_req->size() == 4u);
    CHECK((*by_req)[0].id == "core.base");
    CHECK((*by_req)[1].id == "core.opt");
    CHECK((*by_req)[2].id == "mod.zeta");
    CHECK((*by_req)[3].id == "mod.alpha");
}
