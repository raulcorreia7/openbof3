#include <engine/core/vfs/dev_overlay.hpp>
#include <engine/core/vfs/packages.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <doctest/doctest.h>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace path_section {

namespace {
using namespace io;

bool FileIs(std::string_view path, std::string_view expected) {
    return NormalizePath(path) == std::string(expected);
}
bool FileFails(std::string_view path, PathError error) {
    return NormalizePath(path) == std::unexpected(error);
}
bool DirIs(std::string_view path, std::string_view expected) {
    return NormalizeDirectory(path) == std::string(expected);
}

void TestCanonical() {
    CHECK(FileIs("data/bin/field.dat", "data/bin/field.dat"));
    CHECK(FileIs("Data\\BIN//Field.DAT;1", "data/bin/field.dat"));
    CHECK(FileIs("./BIN/./WORLD00.DAT", "bin/world00.dat"));
    CHECK(FileIs("SYSTEM.CNF;1", "system.cnf"));
    CHECK(FileIs("README.;1", "readme"));
    CHECK(FileIs("v.1;12", "v.1"));
    CHECK(FileIs("Field.DAT;1/.", "field.dat")); // a trailing "." component changes nothing, like "a/." -> "a"
    CHECK(FileIs("a/.", "a"));
    CHECK(FileIs("caf\xc3\xa9.TXT", "caf\xc3\xa9.txt"));
    CHECK(FileIs("...hidden", "...hidden"));
    CHECK(FileIs(std::string(kMaxComponentSize, 'a'), std::string(kMaxComponentSize, 'a')));
}

void TestRejected() {
    CHECK(FileFails("", PathError::Empty));
    CHECK(FileFails(".", PathError::Empty));
    CHECK(FileFails("bin/", PathError::Empty));
    CHECK(FileFails("bin/;1", PathError::Empty));
    CHECK(FileFails("bin/.;1", PathError::Empty));
    CHECK(FileFails("/bin/a", PathError::Absolute));
    CHECK(FileFails("\\bin\\a", PathError::Absolute));
    CHECK(FileFails("C:/bin/a", PathError::Absolute));
    CHECK(FileFails("c:a", PathError::Absolute));
    CHECK(FileFails("../a", PathError::Traversal));
    CHECK(FileFails("bin/../../a", PathError::Traversal));
    CHECK(FileFails("bin\\..\\a", PathError::Traversal));
    CHECK(FileFails("bin/a:stream", PathError::InvalidCharacter));
    CHECK(FileFails("bin/a\nb", PathError::InvalidCharacter));
    CHECK(FileFails(std::string("a\0b", 3), PathError::InvalidCharacter));
    CHECK(FileFails("bin;1/a", PathError::InvalidCharacter));
    CHECK(FileFails("a;b", PathError::InvalidCharacter));
    CHECK(FileFails("a;", PathError::InvalidCharacter));
    CHECK(FileFails(std::string(kMaxComponentSize + 1, 'a'), PathError::TooLong));
    CHECK(FileFails(std::string(kMaxPathSize + 1, 'a'), PathError::TooLong));
}

void TestDirectory() {
    CHECK(DirIs("", ""));
    CHECK(DirIs(".", ""));
    CHECK(DirIs("BIN/", "bin"));
    CHECK(DirIs("Data\\Bin\\", "data/bin"));
    CHECK(NormalizeDirectory("/") == std::unexpected(PathError::Absolute));
    CHECK(NormalizeDirectory("bin/..") == std::unexpected(PathError::Traversal));
    CHECK(NormalizeDirectory("bin;1") == std::unexpected(PathError::InvalidCharacter));
}
} // namespace

TEST_CASE("foundation_io_path") {

    TestCanonical();
    TestRejected();
    TestDirectory();
}

} // namespace path_section

namespace packages_section {

namespace {
using namespace io;
using kind = PackageProblem::Kind;

bool Fails(const std::vector<Package>& packages, const PackageProblem& wanted) {
    return PlanPackages(packages) == std::unexpected(wanted);
}

void TestOrder() {
    const std::vector<Package> packages{
        {"fixes", {1, 2, 0}, {}, {}, {}},
        {"voices", {1, 0, 0}, {{"fixes", {1, 1, 0}}}, {}, {}},
        {"hd", {2, 0, 0}, {}, {}, {}},
        {"remix", {1, 0, 0}, {{"voices", {}}}, {"hd", "absent"}, {}},
    };
    const auto plan = PlanPackages(packages);
    const std::vector<PlannedPackage> wanted{{"fixes", 0}, {"hd", 0}, {"voices", 1}, {"remix", 2}};
    CHECK((plan && *plan == wanted));
    CHECK((PlanPackages({}) == std::vector<PlannedPackage>{}));
    const std::vector<Package> loose{{"b", {}, {}, {"a"}, {}}, {"a", {}, {}, {}, {}}};
    const std::vector<PlannedPackage> loose_plan{{"a", 0}, {"b", 1}};
    const auto ordered = PlanPackages(loose);
    CHECK((ordered && *ordered == loose_plan));
}

void TestProblems() {
    CHECK(Fails({{"a", {}, {}, {}, {}}, {"a", {}, {}, {}, {}}}, {kind::DuplicateId, "a", ""}));
    // Input order never changes which problem is reported.
    const Package a{"a", {}, {}, {}, {}};
    const Package z{"z", {}, {}, {}, {}};
    CHECK((Fails({z, z, a, a}, {kind::DuplicateId, "a", ""}) && Fails({a, a, z, z}, {kind::DuplicateId, "a", ""})));
    const std::vector<Package> phased{
        {"z", {}, {{"gone", {}}}, {}, {}}, {"a", {}, {{"b", {}}}, {}, {}}, {"b", {}, {}, {"a"}, {}}};
    CHECK(Fails(phased, {kind::MissingDependency, "z", "gone"})); // dependency checks come before cycles
    CHECK(Fails({{"a", {}, {{"b", {}}}, {}, {}}}, {kind::MissingDependency, "a", "b"}));
    CHECK(
        Fails({{"a", {}, {{"b", {1, 3, 0}}}, {}, {}}, {"b", {1, 2, 9}, {}, {}, {}}}, {kind::VersionTooOld, "a", "b"}));
    CHECK(PlanPackages({{"a", {}, {{"b", {1, 2, 9}}}, {}, {}}, {"b", {1, 2, 9}, {}, {}, {}}}).has_value());
    CHECK(Fails({{"a", {}, {}, {}, {"b"}}, {"b", {}, {}, {}, {}}}, {kind::Conflict, "a", "b"}));
    CHECK(Fails({{"a", {}, {{"b", {}}}, {}, {}}, {"b", {}, {}, {"a"}, {}}}, {kind::Cycle, "a", ""}));
}
void TestRequestOrder() {
    // Independent packages follow caller request order under by_request while default by_level sorts by (level, id).
    const std::vector<Package> indep{{"zeta", {}, {}, {}, {}}, {"alpha", {}, {}, {}, {}}};
    CHECK((PlanPackages(indep) == std::vector<PlannedPackage>{{"alpha", 0}, {"zeta", 0}}));
    CHECK((PlanPackages(indep, PackageOrder::ByRequest) == std::vector<PlannedPackage>{{"zeta", 0}, {"alpha", 0}}));

    // Cross-depth independent packs keep caller order (level-1 labels stays after level-2 quick_plus).
    const std::vector<Package> cross_depth{
        {"base", {1, 0, 0}, {}, {}, {}},
        {"quick", {1, 0, 0}, {{"base", {1, 0, 0}}}, {}, {}},
        {"quick_plus", {1, 0, 0}, {{"base", {1, 0, 0}}, {"quick", {1, 0, 0}}}, {}, {}},
        {"labels", {1, 0, 0}, {{"base", {1, 0, 0}}}, {}, {}},
    };
    const std::vector<PlannedPackage> want_level{{"base", 0}, {"labels", 1}, {"quick", 1}, {"quick_plus", 2}};
    const std::vector<PlannedPackage> want_request{{"base", 0}, {"quick", 1}, {"quick_plus", 2}, {"labels", 1}};
    CHECK((PlanPackages(cross_depth) == want_level));
    CHECK((PlanPackages(cross_depth, PackageOrder::ByRequest) == want_request));

    // Transitive / implicit dependency chain pulls predecessors in ahead of dependent while preserving later packs.
    const std::vector<Package> chain{
        {"base", {1, 0, 0}, {}, {}, {}},
        {"c", {1, 0, 0}, {{"b", {1, 0, 0}}}, {}, {}},
        {"indep", {1, 0, 0}, {{"base", {1, 0, 0}}}, {}, {}},
        {"a", {1, 0, 0}, {{"base", {1, 0, 0}}}, {}, {}},
        {"b", {1, 0, 0}, {{"a", {1, 0, 0}}}, {}, {}},
    };
    const std::vector<PlannedPackage> want_chain{{"base", 0}, {"a", 1}, {"b", 2}, {"c", 3}, {"indep", 1}};
    CHECK((PlanPackages(chain, PackageOrder::ByRequest) == want_chain));

    // Diamond dependencies follow caller order of predecessors regardless of manifest list order.
    const std::vector<Package> diamond{
        {"top", {}, {{"z", {}}, {"y", {}}}, {}, {}},
        {"y", {}, {}, {}, {}},
        {"z", {}, {}, {}, {}},
    };
    const std::vector<PlannedPackage> want_diamond{{"y", 0}, {"z", 0}, {"top", 1}};
    CHECK((PlanPackages(diamond, PackageOrder::ByRequest) == want_diamond));

    // load_after (including chained after + absent target) overrides caller order.
    const std::vector<Package> after_chain{
        {"base", {}, {}, {}, {}},
        {"final", {}, {{"base", {}}}, {"mid", "absent"}, {}},
        {"mid", {}, {{"base", {}}}, {"early"}, {}},
        {"early", {}, {{"base", {}}}, {}, {}},
    };
    const std::vector<PlannedPackage> want_after{{"base", 0}, {"early", 1}, {"mid", 2}, {"final", 3}};
    CHECK((PlanPackages(after_chain, PackageOrder::ByRequest) == want_after));

    // Validation problems remain identical under by_request.
    CHECK(PlanPackages({{"z", {}, {}, {}, {}}, {"z", {}, {}, {}, {}}, {"a", {}, {}, {}, {}}, {"a", {}, {}, {}, {}}},
                       PackageOrder::ByRequest) == std::unexpected(PackageProblem{kind::DuplicateId, "a", ""}));
    CHECK(PlanPackages({{"a", {}, {{"b", {}}}, {}, {}}, {"b", {}, {}, {"a"}, {}}}, PackageOrder::ByRequest) ==
          std::unexpected(PackageProblem{kind::Cycle, "a", ""}));
}
} // namespace

TEST_CASE("foundation_io_packages") {

    TestOrder();
    TestProblems();
    TestRequestOrder();
}

} // namespace packages_section

namespace source_section {

namespace {
using namespace io;
using namespace core;

std::vector<std::byte> Sequence(usize count, unsigned first) {
    std::vector<std::byte> bytes(count);
    for (usize i = 0; i < count; ++i) bytes[i] = static_cast<std::byte>(first + i);
    return bytes;
}

bool StartsWith(std::span<const std::byte> bytes, unsigned first, usize count) {
    for (usize i = 0; i < count; ++i)
        if (bytes[i] != static_cast<std::byte>(first + i)) return false;
    return true;
}

// Promises more bytes than it delivers, like a file truncated underneath its reader.
class ShortSource final : public ByteSource {
public:
    explicit ShortSource(u64 promised, usize delivered, bool fail = false)
        : m_promised(promised), m_delivered(delivered), m_fail(fail) {}
    u64 size() const noexcept override { return m_promised; }
    std::expected<usize, ReadError> ReadAt(u64, std::span<std::byte> out) const override {
        if (m_fail) return std::unexpected(ReadError::SourceFailed);
        const auto count = std::min(out.size(), m_delivered);
        for (usize i = 0; i < count; ++i) out[i] = std::byte{0xee};
        return count;
    }

private:
    u64 m_promised;
    usize m_delivered;
    bool m_fail;
};

void TestMemory() {
    const auto bytes = Sequence(10, 0);
    const MemorySource borrowed{std::span<const std::byte>(bytes)};
    const MemorySource owned{Sequence(10, 0)};
    for (const ByteSource* source :
         {static_cast<const ByteSource*>(&borrowed), static_cast<const ByteSource*>(&owned)}) {
        std::array<std::byte, 4> out{};
        CHECK(source->size() == 10);
        CHECK((source->ReadAt(3, out) == 4u && StartsWith(out, 3, 4)));
        CHECK((source->ReadAt(8, out) == 2u && StartsWith(out, 8, 2) && out[2] == std::byte{5}));
        CHECK(source->ReadAt(10, out) == 0u);
        CHECK(source->ReadAt(11, out) == std::unexpected(ReadError::OutOfRange));
        CHECK(source->ReadAt(std::numeric_limits<u64>::max(), out) == std::unexpected(ReadError::OutOfRange));
        CHECK(source->ReadAt(0, std::span<std::byte>()) == 0u);
    }
    const MemorySource empty{std::vector<std::byte>()};
    std::array<std::byte, 1> out{};
    CHECK((empty.size() == 0 && empty.ReadAt(0, out) == 0u));
}

void TestReadExact() {
    const MemorySource source{Sequence(6, 0x10)};
    std::array<std::byte, 4> out{};
    out.fill(std::byte{0xaa});
    CHECK((ReadExact(source, 2, out).has_value() && StartsWith(out, 0x12, 4)));

    out.fill(std::byte{0xaa});
    CHECK(ReadExact(source, 3, out) == std::unexpected(ReadError::OutOfRange));
    CHECK((out[0] == std::byte{0xaa} && out[3] == std::byte{0xaa}));
    CHECK(ReadExact(source, 7, std::span<std::byte>()) == std::unexpected(ReadError::OutOfRange));
    CHECK(ReadExact(source, 6, std::span<std::byte>()).has_value());

    const ShortSource truncated{8, 3};
    CHECK(ReadExact(truncated, 0, out) == std::unexpected(ReadError::SourceFailed));
    const ShortSource failing{8, 0, true};
    CHECK(ReadExact(failing, 0, out) == std::unexpected(ReadError::SourceFailed));
}

void TestSlice() {
    const MemorySource parent{Sequence(16, 0)};
    const SliceSource slice{parent, 4, 8};
    std::array<std::byte, 6> out{};
    CHECK(slice.size() == 8);
    CHECK((slice.ReadAt(0, out) == 6u && StartsWith(out, 4, 6)));
    CHECK((slice.ReadAt(5, out) == 3u && StartsWith(out, 9, 3)));
    CHECK(slice.ReadAt(8, out) == 0u);
    CHECK(slice.ReadAt(9, out) == std::unexpected(ReadError::OutOfRange));

    const SliceSource nested{slice, 2, 3};
    CHECK((nested.ReadAt(0, out) == 3u && StartsWith(out, 6, 3)));
    const SliceSource whole{parent, 0, 16};
    const SliceSource at_end{parent, 16, 0};
    CHECK((whole.size() == 16 && at_end.ReadAt(0, out) == 0u));

    bool threw = false;
    try {
        SliceSource{parent, 9, 8};
    } catch (const std::out_of_range&) {
        threw = true;
    }
    CHECK(threw);
    threw = false;
    try {
        SliceSource{parent, std::numeric_limits<u64>::max(), 2};
    } catch (const std::out_of_range&) {
        threw = true;
    }
    CHECK(threw);

    const ShortSource truncated{8, 2};
    const SliceSource over_truncated{truncated, 0, 8};
    CHECK(over_truncated.ReadAt(0, out) == std::unexpected(ReadError::SourceFailed));
}

void TestComposite() {
    const MemorySource a{Sequence(3, 0)};
    const MemorySource none{std::vector<std::byte>()};
    const MemorySource b{Sequence(4, 3)};
    const MemorySource c{Sequence(2, 7)};
    const CompositeSource joined{{a, none, b, none, c}};
    CHECK(joined.size() == 9);

    std::array<std::byte, 9> out{};
    CHECK((joined.ReadAt(0, out) == 9u && StartsWith(out, 0, 9)));
    CHECK((joined.ReadAt(2, std::span(out).first(2)) == 2u && StartsWith(out, 2, 2)));
    CHECK((joined.ReadAt(3, std::span(out).first(4)) == 4u && StartsWith(out, 3, 4)));
    CHECK((joined.ReadAt(6, out) == 3u && StartsWith(out, 6, 3)));
    CHECK((joined.ReadAt(8, out) == 1u && StartsWith(out, 8, 1)));
    CHECK(joined.ReadAt(9, out) == 0u);
    CHECK(joined.ReadAt(10, out) == std::unexpected(ReadError::OutOfRange));
    CHECK((ReadExact(joined, 1, std::span(out).first(7)).has_value() && StartsWith(out, 1, 7)));

    const SliceSource middle{joined, 2, 5};
    CHECK((middle.ReadAt(0, out) == 5u && StartsWith(out, 2, 5)));

    const CompositeSource empty{{}};
    CHECK((empty.size() == 0 && empty.ReadAt(0, out) == 0u));
    const CompositeSource only_empty{{none, none}};
    CHECK((only_empty.size() == 0 && only_empty.ReadAt(0, out) == 0u));

    const ShortSource truncated{4, 1};
    const CompositeSource with_truncated{{a, truncated, c}};
    CHECK(with_truncated.ReadAt(0, std::span(out).first(3)) == 3u);
    CHECK(with_truncated.ReadAt(2, std::span(out).first(3)) == std::unexpected(ReadError::SourceFailed));

    const ShortSource huge{std::numeric_limits<u64>::max(), 0};
    bool threw = false;
    try {
        CompositeSource{{a, huge}};
    } catch (const std::overflow_error&) {
        threw = true;
    }
    CHECK(threw);
}
} // namespace

TEST_CASE("foundation_io_source") {

    TestMemory();
    TestReadExact();
    TestSlice();
    TestComposite();
}

} // namespace source_section

namespace dev_overlay_test_section {

namespace {

using namespace io;

std::vector<std::byte> ToBytes(std::string_view text) {
    std::vector<std::byte> out(text.size());
    for (core::usize i = 0u; i < text.size(); ++i) out[i] = static_cast<std::byte>(text[i]);
    return out;
}

std::shared_ptr<const Mount> MakeMem(std::vector<NamedBytes> files) {
    auto mounted = MakeMemoryMount(std::move(files));
    if (!mounted) throw std::logic_error("test mount rejected");
    return *mounted;
}

std::string ReadTextFile(const Vfs& table, std::string_view path) {
    auto src = table.Open(path);
    if (!src) return "<error>";
    std::string out(static_cast<core::usize>((*src)->size()), '\0');
    const auto read = (*src)->ReadAt(0u, std::as_writable_bytes(std::span(out)));
    return read && *read == out.size() ? out : "<short>";
}

} // namespace

TEST_CASE("dev_overlay normalizes paths and rejects invalid inputs") {
    const auto ok = DevPathFor("Textures\\UI//Panel.PNG;1");
    REQUIRE(ok.has_value());
    CHECK(*ok == "dev/textures/ui/panel.png");

    CHECK(DevPathFor("") == std::unexpected(PathError::Empty));
    CHECK(DevPathFor("/etc/passwd") == std::unexpected(PathError::Absolute));
    CHECK(DevPathFor("../secret.bin") == std::unexpected(PathError::Traversal));
    CHECK(DevPathFor("a/../b.bin") == std::unexpected(PathError::Traversal));
}

TEST_CASE("dev_overlay strips dev/ prefix and exposes only dev subtree") {
    const auto root = MakeMem({
        {"dev/textures/a.png", ToBytes("override")},
        {"dev/config/ui.toml", ToBytes("ui_dev")},
        {"textures/a.png", ToBytes("ignored_outside_dev")},
        {"other.txt", ToBytes("ignored")},
    });

    const auto wrapped = MakeDevOverlayMount(root);
    REQUIRE(wrapped != nullptr);

    const auto listed = wrapped->ListFiles();
    REQUIRE(listed.has_value());
    const std::vector<std::string> expected{"config/ui.toml", "textures/a.png"};
    CHECK(*listed == expected);

    CHECK(wrapped->Stat("other.txt") == std::unexpected(VfsError::NotFound));
    const auto info = wrapped->Stat("textures/a.png");
    REQUIRE(info.has_value());
    CHECK_FALSE(info->directory);
    CHECK(info->size == 8u);

    CHECK(MakeDevOverlayMount(nullptr) == nullptr);
}

TEST_CASE("dev_overlay live-overrides base mounts, tracks overrides, replaces, and detaches cleanly") {
    Vfs table;
    table.Add(MakeMem({
                  {"textures/a.png", ToBytes("base_a")},
                  {"textures/b.png", ToBytes("base_b")},
              }),
              0);
    table.Add(MakeMem({
                  {"textures/a.png", ToBytes("mod_a")},
              }),
              500);

    CHECK(ReadTextFile(table, "textures/a.png") == "mod_a");

    DevOverlay overlay;
    CHECK_FALSE(overlay.Active());
    CHECK_FALSE(overlay.IsOverridden(table, "textures/a.png"));

    const auto first_root = MakeMem({
        {"dev/textures/a.png", ToBytes("dev_v1")},
    });
    REQUIRE(overlay.AttachFromRoot(table, first_root));
    CHECK(overlay.Active());
    CHECK(overlay.MountId() != 0u);
    CHECK(overlay.IsOverridden(table, "textures/a.png"));
    CHECK_FALSE(overlay.IsOverridden(table, "textures/b.png"));
    CHECK(ReadTextFile(table, "textures/a.png") == "dev_v1");
    CHECK(ReadTextFile(table, "textures/b.png") == "base_b");

    // Remount replaces the previous overlay cleanly.
    const auto second_root = MakeMem({
        {"dev/textures/a.png", ToBytes("dev_v2")},
        {"dev/textures/b.png", ToBytes("dev_b")},
    });
    const auto old_id = overlay.MountId();
    REQUIRE(overlay.AttachFromRoot(table, second_root));
    CHECK(overlay.MountId() != old_id);
    CHECK(overlay.IsOverridden(table, "textures/b.png"));
    CHECK(ReadTextFile(table, "textures/a.png") == "dev_v2");
    CHECK(ReadTextFile(table, "textures/b.png") == "dev_b");

    // Detach restores lower layers cleanly.
    CHECK(overlay.Detach(table));
    CHECK_FALSE(overlay.Active());
    CHECK_FALSE(overlay.IsOverridden(table, "textures/a.png"));
    CHECK(ReadTextFile(table, "textures/a.png") == "mod_a");
    CHECK(ReadTextFile(table, "textures/b.png") == "base_b");
    CHECK_FALSE(overlay.Detach(table));
}

} // namespace dev_overlay_test_section

namespace vfs_section {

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

} // namespace vfs_section
