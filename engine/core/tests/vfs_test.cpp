#include <engine/core/asset_store.hpp>
#include <engine/core/blake3.hpp>
#include <engine/core/cook/asset_pipeline.hpp>
#include <engine/core/cook/default_processors.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/core/vfs/chunked_source.hpp>
#include <engine/core/vfs/dev_overlay.hpp>
#include <engine/core/vfs/packages.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/core/vfs/remote_stream.hpp>
#include <engine/core/vfs/source.hpp>
#include <engine/core/vfs/vfs.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <atomic>
#include <cstring>
#include <doctest/doctest.h>
#include <fixtures/test_helpers.hpp>
#include <limits>
#include <memory>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using namespace core;
using namespace core::literals;
using namespace io;
using fixtures::ToBytes;

std::shared_ptr<const Mount> Mem(std::vector<NamedBytes> files) {
    auto m = MakeMemoryMount(std::move(files));
    if (!m) throw std::logic_error("test mount rejected");
    return *m;
}

std::string ReadAll(const Vfs& vfs, std::string_view path) {
    auto src = vfs.Open(path);
    if (!src) return "<error>";
    std::string out(static_cast<usize>((*src)->size()), '\0');
    const auto n = (*src)->ReadAt(0u, std::as_writable_bytes(std::span{out}));
    return (n && *n == out.size()) ? out : "<short>";
}

bool Lists(const std::expected<std::vector<DirEntry>, VfsError>& actual,
           std::initializer_list<std::pair<StrView, bool>> wanted) {
    return actual.has_value() && std::ranges::equal(*actual, wanted, [](const DirEntry& a, const auto& w) {
               return a.name == w.first && a.directory == w.second;
           });
}

std::vector<byte> Seq(usize n, unsigned first) {
    std::vector<byte> b(n);
    for (usize i = 0u; i < n; ++i) b[i] = static_cast<byte>(first + i);
    return b;
}

bool StartsWith(std::span<const byte> b, unsigned first, usize n) {
    for (usize i = 0u; i < n; ++i)
        if (b[i] != static_cast<byte>(first + i)) return false;
    return true;
}

class ShortSource final : public ByteSource {
public:
    ShortSource(u64 promised, usize delivered, bool fail = false) : m_p(promised), m_d(delivered), m_fail(fail) {}
    u64 size() const noexcept override { return m_p; }
    std::expected<usize, ReadError> ReadAt(u64, MutByteSpan out) const override {
        if (m_fail) return std::unexpected(ReadError::SourceFailed);
        const usize n = std::min(out.size(), m_d);
        std::fill_n(out.data(), n, byte{0xee});
        return n;
    }

private:
    u64 m_p;
    usize m_d;
    bool m_fail;
};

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

class VanishingMount final : public Mount {
public:
    mutable int lookups = 0;
    std::expected<EntryInfo, VfsError> Stat(std::string_view) const override {
        return ++lookups == 1 ? std::expected<EntryInfo, VfsError>{EntryInfo{4, false}}
                              : std::unexpected(VfsError::NotFound);
    }
    std::expected<std::unique_ptr<ByteSource>, VfsError> Open(std::string_view) const override {
        return std::unexpected(VfsError::NotFound);
    }
    std::expected<std::vector<DirEntry>, VfsError> List(std::string_view) const override {
        return std::unexpected(VfsError::NotFound);
    }
};

class MutableMemoryMount final : public Mount {
public:
    void Set(Str path, std::vector<byte> data) {
        std::scoped_lock lk(m_mtx);
        m_files[std::move(path)] = std::move(data);
    }
    std::expected<EntryInfo, VfsError> Stat(std::string_view p) const override {
        std::scoped_lock lk(m_mtx);
        const auto it = m_files.find(Str(p));
        return it == m_files.end() ? std::unexpected(VfsError::NotFound)
                                   : std::expected<EntryInfo, VfsError>{EntryInfo{it->second.size(), false}};
    }
    std::expected<std::unique_ptr<ByteSource>, VfsError> Open(std::string_view p) const override {
        std::scoped_lock lk(m_mtx);
        const auto it = m_files.find(Str(p));
        return it == m_files.end()
                   ? std::unexpected(VfsError::NotFound)
                   : std::expected<std::unique_ptr<ByteSource>, VfsError>{std::make_unique<MemorySource>(it->second)};
    }
    std::expected<std::vector<DirEntry>, VfsError> List(std::string_view) const override {
        return std::vector<DirEntry>{};
    }

private:
    mutable std::mutex m_mtx;
    ankerl::unordered_dense::map<Str, std::vector<byte>> m_files;
};

TEST_CASE("foundation_io_path: canonical, rejected, and directory normalization") {
    for (const auto& [in, exp] : std::array<std::pair<std::string_view, std::string_view>, 10>{{
             {"data/bin/field.dat", "data/bin/field.dat"},
             {"Data\\BIN//Field.DAT;1", "data/bin/field.dat"},
             {"./BIN/./WORLD00.DAT", "bin/world00.dat"},
             {"SYSTEM.CNF;1", "system.cnf"},
             {"README.;1", "readme"},
             {"v.1;12", "v.1"},
             {"Field.DAT;1/.", "field.dat"},
             {"a/.", "a"},
             {"caf\xc3\xa9.TXT", "caf\xc3\xa9.txt"},
             {"...hidden", "...hidden"},
         }}) {
        CHECK(NormalizePath(in) == std::string(exp));
    }
    CHECK(NormalizePath(std::string(kMaxComponentSize, 'a')) == std::string(kMaxComponentSize, 'a'));

    for (const auto& [in, err] : std::array<std::pair<std::string_view, PathError>, 18>{{
             {"", PathError::Empty},
             {".", PathError::Empty},
             {"bin/", PathError::Empty},
             {"bin/;1", PathError::Empty},
             {"bin/.;1", PathError::Empty},
             {"/bin/a", PathError::Absolute},
             {"\\bin\\a", PathError::Absolute},
             {"C:/bin/a", PathError::Absolute},
             {"c:a", PathError::Absolute},
             {"../a", PathError::Traversal},
             {"bin/../../a", PathError::Traversal},
             {"bin\\..\\a", PathError::Traversal},
             {"bin/a:stream", PathError::InvalidCharacter},
             {"bin/a\nb", PathError::InvalidCharacter},
             {"bin;1/a", PathError::InvalidCharacter},
             {"a;b", PathError::InvalidCharacter},
             {"a;", PathError::InvalidCharacter},
             {std::string_view("a\0b", 3u), PathError::InvalidCharacter},
         }}) {
        CHECK(NormalizePath(in) == std::unexpected(err));
    }
    CHECK(NormalizePath(std::string(kMaxComponentSize + 1u, 'a')) == std::unexpected(PathError::TooLong));
    CHECK(NormalizePath(std::string(kMaxPathSize + 1u, 'a')) == std::unexpected(PathError::TooLong));

    for (const auto& [in, exp] : std::array<std::pair<std::string_view, std::string_view>, 4>{
             {{"", ""}, {".", ""}, {"BIN/", "bin"}, {"Data\\Bin\\", "data/bin"}}}) {
        CHECK(NormalizeDirectory(in) == std::string(exp));
    }
    CHECK(NormalizeDirectory("/") == std::unexpected(PathError::Absolute));
    CHECK(NormalizeDirectory("bin/..") == std::unexpected(PathError::Traversal));
    CHECK(NormalizeDirectory("bin;1") == std::unexpected(PathError::InvalidCharacter));
}

TEST_CASE("foundation_io_packages: ordering, problems, ByRequest, optional_depends, replaces, tie_break_rank") {
    using K = PackageProblem::Kind;
    const std::vector<Package> pkgs{{"fixes", {1, 2, 0}, {}, {}, {}},
                                    {"voices", {1, 0, 0}, {{"fixes", {1, 1, 0}}}, {}, {}},
                                    {"hd", {2, 0, 0}, {}, {}, {}},
                                    {"remix", {1, 0, 0}, {{"voices", {}}}, {"hd", "absent"}, {}}};
    CHECK(PlanPackages(pkgs) == std::vector<PlannedPackage>{{"fixes", 0}, {"hd", 0}, {"voices", 1}, {"remix", 2}});
    CHECK(PlanPackages({}) == std::vector<PlannedPackage>{});
    CHECK(PlanPackages({{"b", {}, {}, {"a"}, {}}, {"a", {}, {}, {}, {}}}) ==
          std::vector<PlannedPackage>{{"a", 0}, {"b", 1}});

    const Package pa{"a", {}, {}, {}, {}};
    const Package pz{"z", {}, {}, {}, {}};
    CHECK(PlanPackages({pa, pa}) == std::unexpected(PackageProblem{K::DuplicateId, "a", ""}));
    CHECK(PlanPackages({pz, pz, pa, pa}) == std::unexpected(PackageProblem{K::DuplicateId, "a", ""}));
    CHECK(PlanPackages({pa, pa, pz, pz}) == std::unexpected(PackageProblem{K::DuplicateId, "a", ""}));
    CHECK(PlanPackages({{"z", {}, {{"gone", {}}}, {}, {}}, {"a", {}, {{"b", {}}}, {}, {}}, {"b", {}, {}, {"a"}, {}}}) ==
          std::unexpected(PackageProblem{K::MissingDependency, "z", "gone"}));
    CHECK(PlanPackages({{"a", {}, {{"b", {1, 3, 0}}}, {}, {}}, {"b", {1, 2, 9}, {}, {}, {}}}) ==
          std::unexpected(PackageProblem{K::VersionTooOld, "a", "b"}));
    CHECK(PlanPackages({{"a", {}, {{"b", {1, 2, 9}}}, {}, {}}, {"b", {1, 2, 9}, {}, {}, {}}}).has_value());
    CHECK(PlanPackages({{"a", {}, {}, {}, {"b"}}, {"b", {}, {}, {}, {}}}) ==
          std::unexpected(PackageProblem{K::Conflict, "a", "b"}));
    CHECK(PlanPackages({{"a", {}, {{"b", {}}}, {}, {}}, {"b", {}, {}, {"a"}, {}}}) ==
          std::unexpected(PackageProblem{K::Cycle, "a", ""}));

    // ByRequest ordering.
    const std::vector<Package> indep{{"zeta", {}, {}, {}, {}}, {"alpha", {}, {}, {}, {}}};
    CHECK(PlanPackages(indep) == std::vector<PlannedPackage>{{"alpha", 0}, {"zeta", 0}});
    CHECK(PlanPackages(indep, PackageOrder::ByRequest) == std::vector<PlannedPackage>{{"zeta", 0}, {"alpha", 0}});
    const std::vector<Package> xdepth{{"base", {1, 0, 0}, {}, {}, {}},
                                      {"quick", {1, 0, 0}, {{"base", {1, 0, 0}}}, {}, {}},
                                      {"quick_plus", {1, 0, 0}, {{"base", {1, 0, 0}}, {"quick", {1, 0, 0}}}, {}, {}},
                                      {"labels", {1, 0, 0}, {{"base", {1, 0, 0}}}, {}, {}}};
    CHECK(PlanPackages(xdepth) ==
          std::vector<PlannedPackage>{{"base", 0}, {"labels", 1}, {"quick", 1}, {"quick_plus", 2}});
    CHECK(PlanPackages(xdepth, PackageOrder::ByRequest) ==
          std::vector<PlannedPackage>{{"base", 0}, {"quick", 1}, {"quick_plus", 2}, {"labels", 1}});
    CHECK(PlanPackages({{"base", {1, 0, 0}, {}, {}, {}},
                        {"c", {1, 0, 0}, {{"b", {1, 0, 0}}}, {}, {}},
                        {"indep", {1, 0, 0}, {{"base", {1, 0, 0}}}, {}, {}},
                        {"a", {1, 0, 0}, {{"base", {1, 0, 0}}}, {}, {}},
                        {"b", {1, 0, 0}, {{"a", {1, 0, 0}}}, {}, {}}},
                       PackageOrder::ByRequest) ==
          std::vector<PlannedPackage>{{"base", 0}, {"a", 1}, {"b", 2}, {"c", 3}, {"indep", 1}});
    CHECK(PlanPackages({{"top", {}, {{"z", {}}, {"y", {}}}, {}, {}}, {"y", {}, {}, {}, {}}, {"z", {}, {}, {}, {}}},
                       PackageOrder::ByRequest) == std::vector<PlannedPackage>{{"y", 0}, {"z", 0}, {"top", 1}});
    CHECK(PlanPackages({{"base", {}, {}, {}, {}},
                        {"final", {}, {{"base", {}}}, {"mid", "absent"}, {}},
                        {"mid", {}, {{"base", {}}}, {"early"}, {}},
                        {"early", {}, {{"base", {}}}, {}, {}}},
                       PackageOrder::ByRequest) ==
          std::vector<PlannedPackage>{{"base", 0}, {"early", 1}, {"mid", 2}, {"final", 3}});
    CHECK(PlanPackages({pz, pz, pa, pa}, PackageOrder::ByRequest) ==
          std::unexpected(PackageProblem{K::DuplicateId, "a", ""}));
    CHECK(PlanPackages({{"a", {}, {{"b", {}}}, {}, {}}, {"b", {}, {}, {"a"}, {}}}, PackageOrder::ByRequest) ==
          std::unexpected(PackageProblem{K::Cycle, "a", ""}));

    // Unified optional_depends, replaces, tie_break_rank.
    std::vector<Package> uni{
        {"mod.zeta", {1, 0, 0}, {{"core.base", {1, 0, 0}}}, {}, {}, {{"core.opt", {1, 2, 0}}}, {}, 2u},
        {"core.opt", {1, 3, 0}, {{"core.base", {1, 0, 0}}}, {}, {}, {}, {}, 1u},
        {"core.old_base", {1, 0, 0}, {}, {}, {}, {}, {}, 0u},
        {"core.base", {1, 0, 0}, {}, {}, {}, {}, {"core.old_base", "core.base"}, 0u},
        {"mod.alpha", {1, 0, 0}, {{"core.base", {1, 0, 0}}}, {}, {}, {{"absent.opt", {9, 0, 0}}}, {}, 2u},
    };
    std::vector<std::string> rep;
    CHECK(PlanPackages(uni, PackageOrder::ByLevel, &rep) ==
          std::vector<PlannedPackage>{{"core.base", 0}, {"core.opt", 1}, {"mod.alpha", 1}, {"mod.zeta", 2}});
    CHECK(rep == std::vector<std::string>{"core.old_base"});
    rep.clear();
    CHECK(PlanPackages(uni, PackageOrder::ByRequest, &rep) ==
          std::vector<PlannedPackage>{{"core.base", 0}, {"core.opt", 1}, {"mod.zeta", 2}, {"mod.alpha", 1}});
    CHECK(rep == std::vector<std::string>{"core.old_base"});
    uni[1].version = {1, 1, 0};
    CHECK(PlanPackages(uni, PackageOrder::ByLevel) ==
          std::unexpected(PackageProblem{K::VersionTooOld, "mod.zeta", "core.opt"}));
}

TEST_CASE("foundation_io_source: MemorySource, ReadExact, SliceSource, and CompositeSource") {
    const auto b10 = Seq(10u, 0u);
    const MemorySource borrowed{std::span<const byte>{b10}};
    const MemorySource owned{Seq(10u, 0u)};
    const MemorySource empty{std::vector<byte>{}};
    for (const ByteSource* s : {static_cast<const ByteSource*>(&borrowed), static_cast<const ByteSource*>(&owned)}) {
        std::array<byte, 4> out{};
        CHECK((s->size() == 10u && s->ReadAt(3u, out) == 4u && StartsWith(out, 3u, 4u)));
        CHECK((s->ReadAt(8u, out) == 2u && StartsWith(out, 8u, 2u) && out[2] == byte{5}));
        CHECK((s->ReadAt(10u, out) == 0u && s->ReadAt(0u, {}) == 0u &&
               s->ReadAt(11u, out) == std::unexpected(ReadError::OutOfRange) &&
               s->ReadAt(std::numeric_limits<u64>::max(), out) == std::unexpected(ReadError::OutOfRange)));
    }
    std::array<byte, 9> buf{};
    CHECK((empty.size() == 0u && empty.ReadAt(0u, std::span{buf}.first(1u)) == 0u));

    const MemorySource s6{Seq(6u, 0x10u)};
    std::array<byte, 4> out4{};
    out4.fill(byte{0xaa});
    CHECK((ReadExact(s6, 2u, out4).has_value() && StartsWith(out4, 0x12u, 4u)));
    out4.fill(byte{0xaa});
    CHECK((ReadExact(s6, 3u, out4) == std::unexpected(ReadError::OutOfRange) && out4[0] == byte{0xaa} &&
           out4[3] == byte{0xaa}));
    CHECK((ReadExact(s6, 7u, {}) == std::unexpected(ReadError::OutOfRange) && ReadExact(s6, 6u, {}).has_value()));
    CHECK(ReadExact(ShortSource{8u, 3u}, 0u, out4) == std::unexpected(ReadError::SourceFailed));
    CHECK(ReadExact(ShortSource{8u, 0u, true}, 0u, out4) == std::unexpected(ReadError::SourceFailed));

    const MemorySource p16{Seq(16u, 0u)};
    const SliceSource sl{p16, 4u, 8u};
    const SliceSource nested{sl, 2u, 3u};
    std::array<byte, 6> out6{};
    CHECK((sl.size() == 8u && sl.ReadAt(0u, out6) == 6u && StartsWith(out6, 4u, 6u) && sl.ReadAt(5u, out6) == 3u &&
           StartsWith(out6, 9u, 3u) && sl.ReadAt(8u, out6) == 0u &&
           sl.ReadAt(9u, out6) == std::unexpected(ReadError::OutOfRange) && nested.ReadAt(0u, out6) == 3u &&
           StartsWith(out6, 6u, 3u) && SliceSource{p16, 0u, 16u}.size() == 16u &&
           SliceSource{p16, 16u, 0u}.ReadAt(0u, out6) == 0u));
    CHECK_THROWS_AS((void)SliceSource(p16, 9u, 8u), std::out_of_range);
    CHECK_THROWS_AS((void)SliceSource(p16, std::numeric_limits<u64>::max(), 2u), std::out_of_range);
    CHECK(SliceSource{ShortSource{8u, 2u}, 0u, 8u}.ReadAt(0u, out6) == std::unexpected(ReadError::SourceFailed));

    const MemorySource ca{Seq(3u, 0u)};
    const MemorySource cn{std::vector<byte>{}};
    const MemorySource cb{Seq(4u, 3u)};
    const MemorySource cc{Seq(2u, 7u)};
    const CompositeSource joined{{&ca, &cn, &cb, &cn, &cc}};
    CHECK((joined.size() == 9u && joined.ReadAt(0u, buf) == 9u && StartsWith(buf, 0u, 9u) &&
           joined.ReadAt(2u, std::span{buf}.first(2u)) == 2u && StartsWith(buf, 2u, 2u) &&
           joined.ReadAt(3u, std::span{buf}.first(4u)) == 4u && StartsWith(buf, 3u, 4u) &&
           joined.ReadAt(6u, buf) == 3u && StartsWith(buf, 6u, 3u) && joined.ReadAt(8u, buf) == 1u &&
           StartsWith(buf, 8u, 1u) && joined.ReadAt(9u, buf) == 0u &&
           joined.ReadAt(10u, buf) == std::unexpected(ReadError::OutOfRange) &&
           ReadExact(joined, 1u, std::span{buf}.first(7u)).has_value() && StartsWith(buf, 1u, 7u) &&
           SliceSource{joined, 2u, 5u}.ReadAt(0u, buf) == 5u && StartsWith(buf, 2u, 5u) &&
           CompositeSource{{}}.size() == 0u && CompositeSource{{&cn, &cn}}.ReadAt(0u, buf) == 0u));
    const ShortSource trunc{4u, 1u};
    const ShortSource huge{std::numeric_limits<u64>::max(), 0u};
    const CompositeSource wt{{&ca, &trunc, &cc}};
    CHECK((wt.ReadAt(0u, std::span{buf}.first(3u)) == 3u &&
           wt.ReadAt(2u, std::span{buf}.first(3u)) == std::unexpected(ReadError::SourceFailed)));
    CHECK_THROWS_AS((void)CompositeSource({&ca, &huge}), std::overflow_error);
}

TEST_CASE("dev_overlay: path normalization, subtree isolation, live override, replace, and detach") {
    CHECK(DevPathFor("Textures\\UI//Panel.PNG;1") == "dev/textures/ui/panel.png");
    CHECK(DevPathFor("") == std::unexpected(PathError::Empty));
    CHECK(DevPathFor("/etc/passwd") == std::unexpected(PathError::Absolute));
    CHECK(DevPathFor("../secret.bin") == std::unexpected(PathError::Traversal));
    CHECK(DevPathFor("a/../b.bin") == std::unexpected(PathError::Traversal));

    const auto root = Mem({{"dev/textures/a.png", ToBytes("override")},
                           {"dev/config/ui.toml", ToBytes("ui_dev")},
                           {"textures/a.png", ToBytes("ignored")},
                           {"other.txt", ToBytes("ignored")}});
    const auto wrapped = MakeDevOverlayMount(root);
    REQUIRE(wrapped);
    CHECK((wrapped->ListFiles() == std::vector<std::string>{"config/ui.toml", "textures/a.png"} &&
           wrapped->Stat("other.txt") == std::unexpected(VfsError::NotFound) &&
           wrapped->Stat("textures/a.png")->size == 8u && MakeDevOverlayMount(nullptr) == nullptr));

    Vfs vfs;
    vfs.Add(Mem({{"textures/a.png", ToBytes("base_a")}, {"textures/b.png", ToBytes("base_b")}}), 0);
    vfs.Add(Mem({{"textures/a.png", ToBytes("mod_a")}}), 500);
    DevOverlay ov;
    CHECK((ReadAll(vfs, "textures/a.png") == "mod_a" && !ov.Active() && !ov.IsOverridden(vfs, "textures/a.png")));
    REQUIRE(ov.AttachFromRoot(vfs, Mem({{"dev/textures/a.png", ToBytes("dev_v1")}})));
    const auto id1 = ov.MountId();
    CHECK((ov.Active() && id1 != 0u && ov.IsOverridden(vfs, "textures/a.png") &&
           !ov.IsOverridden(vfs, "textures/b.png") && ReadAll(vfs, "textures/a.png") == "dev_v1" &&
           ReadAll(vfs, "textures/b.png") == "base_b"));
    REQUIRE(ov.AttachFromRoot(
        vfs, Mem({{"dev/textures/a.png", ToBytes("dev_v2")}, {"dev/textures/b.png", ToBytes("dev_b")}})));
    CHECK((ov.MountId() != id1 && ov.IsOverridden(vfs, "textures/b.png") &&
           ReadAll(vfs, "textures/a.png") == "dev_v2" && ReadAll(vfs, "textures/b.png") == "dev_b"));
    CHECK((ov.Detach(vfs) && !ov.Active() && !ov.IsOverridden(vfs, "textures/a.png") &&
           ReadAll(vfs, "textures/a.png") == "mod_a" && ReadAll(vfs, "textures/b.png") == "base_b" && !ov.Detach(vfs)));
}

TEST_CASE("foundation_io_vfs: mounts, priorities, conflicts, overlaps, slices, dedup, and aliases") {
    // ListFiles & ReadText + VanishingMount.
    const auto lst = Mem({{"data/z", {}}, {"data/a/b", {}}, {"data/a.txt", {}}, {"other", {}}});
    CHECK((lst->ListFiles("data") == std::vector<std::string>{"data/a.txt", "data/a/b", "data/z"} &&
           lst->ListFiles() == std::vector<std::string>{"data/a.txt", "data/a/b", "data/z", "other"} &&
           lst->ListFiles("absent") == std::unexpected(VfsError::NotFound) &&
           BrokenMount{}.ListFiles() == std::unexpected(VfsError::Corrupt)));
    const auto tf = Mem({{"scripts/main", ToBytes(std::string_view("a\0b", 3u))}, {"empty", {}}});
    CHECK((ReadText(*tf, "scripts/main", 3u) == std::string("a\0b", 3u) &&
           ReadText(*tf, "scripts/main", 2u) == std::unexpected(VfsError::TooLarge) &&
           ReadText(*tf, "scripts", 3u) == std::unexpected(VfsError::InvalidPath) &&
           ReadText(*tf, "missing", 3u) == std::unexpected(VfsError::NotFound) && ReadText(*tf, "empty", 0u) == ""));
    {
        Vfs t;
        t.Add(Mem({{"control.luau", ToBytes("base")}}));
        auto van = std::make_shared<VanishingMount>();
        t.Add(van);
        CHECK((ReadText(t, "control.luau", 4u) == std::unexpected(VfsError::Io) && van->lookups == 1 &&
               ReadText(t, "control.luau", 4u) == "base"));
    }

    // MemoryMount names, presence, shadowing, snapshot, SelectFile, priorities, ReadRange, List, SliceMount.
    CHECK(MakeMemoryMount({{"BIN/A.DAT;1", ToBytes("a")}, {"bin/a.dat", ToBytes("b")}}) ==
          std::unexpected(VfsError::Ambiguous));
    CHECK(MakeMemoryMount({{"bin", ToBytes("a")}, {"bin/a.dat", ToBytes("b")}}) ==
          std::unexpected(VfsError::Ambiguous));
    CHECK(MakeMemoryMount({{"../a", ToBytes("a")}}) == std::unexpected(VfsError::InvalidPath));
    CHECK(MakeMemoryMount({}).has_value());

    Vfs pres;
    CHECK(pres.empty());
    const auto pid = pres.Add(Mem({{"empty", {}}}));
    CHECK((!pres.empty() && pres.Remove(pid) && pres.empty() &&
           VfsErrorName(pres.Stat("empty").error()) == "not found" && VfsErrorName(VfsError::Corrupt) == "corrupt"));

    {
        Vfs t;
        const auto base = t.Add(Mem({{"BIN/A.DAT", ToBytes("base-a")}, {"bin/b.dat", ToBytes("base-b")}}));
        const auto mod = t.Add(Mem({{"bin/a.dat", ToBytes("mod-a")}}));
        CHECK((ReadAll(t, "Bin\\A.DAT;1") == "mod-a" && ReadAll(t, "bin/b.dat") == "base-b" &&
               t.Resolve("bin/a.dat")->mount == mod && t.Stat("bin/a.dat")->size == 5u &&
               t.Stat("bin/c.dat") == std::unexpected(VfsError::NotFound) &&
               t.Stat("../bin/a.dat") == std::unexpected(VfsError::InvalidPath)));
        const Vfs snap = t;
        const auto sel = t.SelectFile("BIN/A.DAT;1");
        REQUIRE(sel);
        CHECK((t.Remove(mod) && !t.Remove(mod) && ReadAll(t, "bin/a.dat") == "base-a" &&
               ReadAll(snap, "bin/a.dat") == "mod-a" && t.Resolve("bin/a.dat")->mount == base));
        std::array<byte, 5> p{};
        REQUIRE(ReadExact(**sel->Open(), 0u, p).has_value());
        CHECK(std::ranges::equal(p, ToBytes("mod-a")));
    }

    {
        Vfs t;
        const auto hi = t.Add(Mem({{"x", ToBytes("high")}}), 10);
        t.Add(Mem({{"x", ToBytes("low")}}), 5);
        CHECK(ReadAll(t, "x") == "high");
        t.Add(Mem({{"x", ToBytes("rival")}}), 10);
        CHECK((t.Resolve("x") == std::unexpected(VfsError::Ambiguous) &&
               t.Open("x") == std::unexpected(VfsError::Ambiguous)));
        t.Add(Mem({{"x", ToBytes("top")}}), 11);
        CHECK((ReadAll(t, "x") == "top" && t.Remove(hi)));

        Vfs errs;
        errs.Add(Mem({{"x", ToBytes("base")}}), 0);
        errs.Add(std::make_shared<const BrokenMount>(), 1);
        CHECK((errs.Stat("x") == std::unexpected(VfsError::Corrupt) &&
               errs.List("") == std::unexpected(VfsError::Corrupt)));

        Vfs rng;
        rng.Add(Mem({{"f", ToBytes("0123456789")}}));
        std::array<byte, 4> o{};
        CHECK((rng.ReadRange("f", 2u, o) == 4u && o[0] == byte{'2'} && o[3] == byte{'5'} &&
               rng.ReadRange("f", 8u, o) == 2u && o[1] == byte{'9'} && rng.ReadRange("f", 10u, o) == 0u &&
               rng.ReadRange("f", 11u, o) == std::unexpected(VfsError::OutOfRange) &&
               rng.ReadRange("g", 0u, o) == std::unexpected(VfsError::NotFound)));

        Vfs lt;
        lt.Add(Mem({{"bin/a.dat", ToBytes("1")}, {"bin/sub/c", ToBytes("2")}, {"top", ToBytes("3")}}));
        lt.Add(Mem({{"bin/b.dat", ToBytes("4")}, {"bin/sub", ToBytes("5")}}));
        CHECK((Lists(lt.List("BIN/"), {{"a.dat", false}, {"b.dat", false}, {"sub", false}}) &&
               Lists(lt.List(""), {{"bin", true}, {"top", false}}) && lt.Stat("bin")->directory &&
               lt.List("bin/sub") == std::unexpected(VfsError::NotFound) &&
               lt.Stat("bin/sub/c") == std::unexpected(VfsError::NotFound) &&
               lt.List("none") == std::unexpected(VfsError::NotFound) &&
               lt.List("top") == std::unexpected(VfsError::NotFound) &&
               lt.List("/") == std::unexpected(VfsError::InvalidPath) && Lists(Vfs().List(""), {})));

        const MemorySource arch{ToBytes("HEADERalphabeta")};
        const auto bad_slice1 = MakeSliceMount(arch, {{"a", 10u, 6u}});
        const auto bad_slice2 = MakeSliceMount(arch, {{"a", ~0ULL, 2u}});
        CHECK((bad_slice1 == std::unexpected(VfsError::Corrupt) && bad_slice2 == std::unexpected(VfsError::Corrupt)));
        auto sm = MakeSliceMount(arch, {{"ENTRY/ALPHA", 6u, 5u}, {"entry/beta", 11u, 4u}, {"empty", 15u, 0u}});
        REQUIRE(sm);
        Vfs st;
        st.Add(*sm);
        std::array<byte, 8> sb{};
        CHECK((ReadAll(st, "entry/alpha") == "alpha" && ReadAll(st, "entry/beta") == "beta" &&
               st.Stat("empty")->size == 0u && st.ReadRange("entry/beta", 1u, sb) == 3u && sb[0] == byte{'e'}));
    }

    // Open outlives mount + priority exhaustion.
    {
        std::weak_ptr<const Mount> watch;
        std::unique_ptr<ByteSource> src;
        {
            Vfs t;
            auto p = Mem({{"f", ToBytes("kept alive")}});
            watch = p;
            const auto id = t.Add(std::move(p));
            const Vfs cp = t;
            src = std::move(*cp.Open("f"));
            t.Remove(id);
        }
        std::array<byte, 4> o{};
        CHECK((!watch.expired() && src->ReadAt(5u, o) == 4u && o[0] == byte{'a'} && o[3] == byte{'v'}));
        src.reset();
        CHECK(watch.expired());

        Vfs exh;
        exh.Add(Mem({{"x", ToBytes("max")}}), std::numeric_limits<i32>::max());
        const auto s2 = exh.Add(Mem({{"x", ToBytes("auto-1")}}));
        CHECK(exh.Resolve("x")->mount == s2);
        const auto s3 = exh.Add(Mem({{"x", ToBytes("auto-2")}}));
        CHECK((exh.Resolve("x")->mount == s3 && ReadAll(exh, "x") == "auto-2"));
    }

    // Kind conflicts, barrier, hidden conflict, merged dirs, Overlaps, incremental dir dedup.
    for (const bool file_first : {true, false}) {
        Vfs c;
        Vfs h;
        auto f = Mem({{"x", ToBytes("file")}});
        auto d = Mem({{"x/y", ToBytes("child")}, {"w", ToBytes("w")}});
        c.Add(file_first ? f : d, 1);
        c.Add(file_first ? d : f, 1);
        CHECK((c.List("") == std::unexpected(VfsError::Ambiguous) &&
               c.Resolve("x") == std::unexpected(VfsError::Ambiguous) &&
               c.Resolve("x/y") == std::unexpected(VfsError::Ambiguous) &&
               c.Open("x/y") == std::unexpected(VfsError::Ambiguous)));
        h.Add(file_first ? f : d, 1);
        h.Add(file_first ? d : f, 1);
        const auto top = h.Add(Mem({{"x", ToBytes("top")}}), 2);
        CHECK((Lists(h.List(""), {{"w", false}, {"x", false}}) && ReadAll(h, "x") == "top" &&
               h.Open("x/y") == std::unexpected(VfsError::NotFound)));
        h.Remove(top);
        CHECK(h.List("") == std::unexpected(VfsError::Ambiguous));
    }
    {
        Vfs fod;
        Vfs dof;
        Vfs bar;
        Vfs mrg;
        Vfs ov;
        fod.Add(Mem({{"x/y", ToBytes("c")}, {"z", ToBytes("z")}}), 0);
        fod.Add(Mem({{"x", ToBytes("f")}}), 1);
        CHECK((ReadAll(fod, "x") == "f" && fod.Open("x/y") == std::unexpected(VfsError::NotFound) &&
               fod.List("x") == std::unexpected(VfsError::NotFound) &&
               Lists(fod.List(""), {{"x", false}, {"z", false}})));
        dof.Add(Mem({{"x", ToBytes("f")}}), 0);
        dof.Add(Mem({{"x/y", ToBytes("c")}}), 1);
        CHECK((dof.Stat("x")->directory && dof.Open("x") == std::unexpected(VfsError::NotFound) &&
               ReadAll(dof, "x/y") == "c" && Lists(dof.List(""), {{"x", true}})));
        bar.Add(Mem({{"d/b", ToBytes("low")}}), 1);
        bar.Add(Mem({{"d", ToBytes("mid")}}), 2);
        bar.Add(Mem({{"d/a", ToBytes("hi")}}), 3);
        CHECK((Lists(bar.List("d"), {{"a", false}}) && bar.Open("d/b") == std::unexpected(VfsError::NotFound) &&
               ReadAll(bar, "d/a") == "hi"));
        mrg.Add(Mem({{"d/a", ToBytes("1")}}), 1);
        mrg.Add(Mem({{"d/b", ToBytes("2")}}), 1);
        CHECK((Lists(mrg.List("d"), {{"a", false}, {"b", false}}) && mrg.Stat("d")->directory));

        const auto b =
            ov.Add(Mem({{"a", ToBytes("1")}, {"b/x", ToBytes("2")}, {"c", ToBytes("3")}, {"only", ToBytes("4")}}), 0);
        const auto m = ov.Add(Mem({{"a", ToBytes("5")}, {"c/y", ToBytes("6")}}), 1);
        ov.Add(Mem({{"b", ToBytes("7")}}), 2);
        const auto l = ov.Add(Mem({{"t", ToBytes("8")}}), 3);
        const auto r = ov.Add(Mem({{"t", ToBytes("9")}}), 3);
        CHECK(ov.Overlaps() == std::vector<Vfs::Overlap>{{"a", {m, b}, m},
                                                         {"b/x", {b}, std::unexpected(VfsError::NotFound)},
                                                         {"c", {b}, m},
                                                         {"t", {l, r}, std::unexpected(VfsError::Ambiguous)}});

        std::vector<NamedBytes> deep;
        deep.reserve(100u);
        for (int i = 0; i < 100; ++i) deep.push_back({"deep/a/b/c/file_" + std::to_string(i) + ".txt", ToBytes("ok")});
        Vfs dv;
        Vfs ev;
        dv.Add(Mem(std::move(deep)));
        CHECK((Lists(dv.List(""), {{"deep", true}}) && dv.List("deep/a/b/c")->size() == 100u));
        ev.Add(Mem({{"a-1", ToBytes("1")},
                    {"a.txt", ToBytes("2")},
                    {"a/sub/deep/f1", ToBytes("3")},
                    {"a/sub/deep/f2", ToBytes("4")},
                    {"a/top", ToBytes("5")},
                    {"a0", ToBytes("6")},
                    {"a_2", ToBytes("7")}}));
        CHECK((Lists(ev.List(""), {{"a", true}, {"a-1", false}, {"a.txt", false}, {"a0", false}, {"a_2", false}}) &&
               Lists(ev.List("a"), {{"sub", true}, {"top", false}}) && Lists(ev.List("a/sub"), {{"deep", true}}) &&
               Lists(ev.List("a/sub/deep"), {{"f1", false}, {"f2", false}})));
    }

    // Aliases: override isolation, same-mount precedence, priorities, leases, validation.
    {
        Vfs t;
        auto pack = Mem({{"assets/sprites/bank_a/s0.png", ToBytes("CANON")}, {"assets/other.txt", ToBytes("OTHER")}});
        auto al = MakeAliasedMount(pack, {{R"(Assets\Sprites\Bank_B\S0.PNG;1)", "assets/sprites/bank_a/s0.png"},
                                          {"assets/sprites/bank_c/s0.png", "assets/sprites/bank_a/s0.png"}});
        REQUIRE(al);
        const auto pid_a = t.Add(std::move(*al), 10);
        CHECK((ReadAll(t, "assets/sprites/bank_a/s0.png") == "CANON" &&
               ReadAll(t, "assets/sprites/bank_b/s0.png") == "CANON" &&
               ReadAll(t, "assets/sprites/bank_c/s0.png") == "CANON" &&
               Lists(t.List("assets/sprites"), {{"bank_a", true}, {"bank_b", true}, {"bank_c", true}}) &&
               Lists(t.List("assets/sprites/bank_b"), {{"s0.png", false}})));
        const auto lb = t.Add(Mem({{"assets/sprites/bank_b/s0.png", ToBytes("LOOSE_B")}}), 50);
        CHECK((ReadAll(t, "assets/sprites/bank_b/s0.png") == "LOOSE_B" &&
               ReadAll(t, "assets/sprites/bank_a/s0.png") == "CANON" &&
               t.Resolve("assets/sprites/bank_b/s0.png")->mount == lb && t.Overlaps()->size() == 1u));
        const Vfs snap = t;
        REQUIRE(t.Remove(lb));
        CHECK((ReadAll(t, "assets/sprites/bank_b/s0.png") == "CANON" &&
               t.Resolve("assets/sprites/bank_b/s0.png")->mount == pid_a &&
               ReadAll(snap, "assets/sprites/bank_b/s0.png") == "LOOSE_B"));
        const auto la = t.Add(Mem({{"assets/sprites/bank_a/s0.png", ToBytes("LOOSE_A")}}), 50);
        CHECK((ReadAll(t, "assets/sprites/bank_a/s0.png") == "LOOSE_A" &&
               ReadAll(t, "assets/sprites/bank_b/s0.png") == "CANON" && t.Remove(la) &&
               ReadAll(t, "assets/sprites/bank_a/s0.png") == "CANON"));

        Vfs sm;
        Vfs pr;
        sm.Add(*MakeAliasedMount(Mem({{"a.png", ToBytes("C")}, {"b.png", ToBytes("ED")}}),
                                 {{"b.png", "a.png"}, {"c.png", "a.png"}}),
               10);
        CHECK((ReadAll(sm, "a.png") == "C" && ReadAll(sm, "b.png") == "ED" && ReadAll(sm, "c.png") == "C" &&
               Lists(sm.List(""), {{"a.png", false}, {"b.png", false}, {"c.png", false}})));

        const auto pb = pr.Add(Mem({{"a.png", ToBytes("BA")}, {"b.png", ToBytes("BB")}}), 10);
        const auto pm = pr.Add(*MakeAliasedMount(Mem({{"a.png", ToBytes("REM")}}), {{"b.png", "a.png"}}), 40);
        const auto rv = pr.Add(Mem({{"b.png", ToBytes("RV")}}), 40);
        CHECK((pr.Resolve("b.png") == std::unexpected(VfsError::Ambiguous) && pr.Remove(rv) &&
               ReadAll(pr, "b.png") == "REM" && pr.Remove(pm) && ReadAll(pr, "b.png") == "BB" &&
               pr.Resolve("b.png")->mount == pb));

        std::weak_ptr<const Mount> bw;
        std::unique_ptr<ByteSource> ls;
        {
            Vfs lt;
            auto bk = Mem({{"canon.bin", ToBytes("LEASED_DATA")}});
            bw = bk;
            const auto id = lt.Add(*MakeAliasedMount(std::move(bk), {{"alias.bin", "canon.bin"}}), 10);
            ls = std::move(*lt.Open("alias.bin"));
            REQUIRE(lt.Remove(id));
        }
        std::array<byte, 6> lo{};
        CHECK((!bw.expired() && ls->ReadAt(0u, lo) == 6u && lo[0] == byte{'L'} && lo[5] == byte{'D'}));
        ls.reset();
        CHECK(bw.expired());

        auto bk = Mem({{"a.png", ToBytes("A")}, {"dir/sub.png", ToBytes("S")}});
        CHECK(MakeAliasedMount(nullptr, {{"b.png", "a.png"}}) == std::unexpected(VfsError::Corrupt));
        for (const auto& [k, v] :
             std::array<std::pair<std::string_view, std::string_view>, 5>{{{"../escape.png", "a.png"},
                                                                           {"/abs.png", "a.png"},
                                                                           {"", "a.png"},
                                                                           {"b.png", "../a.png"},
                                                                           {"b.png/", "a.png"}}})
            CHECK(MakeAliasedMount(bk, {{std::string(k), std::string(v)}}) == std::unexpected(VfsError::InvalidPath));
        CHECK(MakeAliasedMount(bk, {{"B.PNG;1", "a.png"}, {"b.png", "a.png"}}) == std::unexpected(VfsError::Ambiguous));
        CHECK(MakeAliasedMount(bk, {{"x", "a.png"}, {"x/y", "a.png"}}) == std::unexpected(VfsError::Ambiguous));
        CHECK(MakeAliasedMount(bk, {{"dir", "a.png"}}) == std::unexpected(VfsError::Ambiguous));
        CHECK(MakeAliasedMount(bk, {{"a.png/child.png", "a.png"}}) == std::unexpected(VfsError::Ambiguous));
        CHECK(MakeAliasedMount(bk, {{"a.png", "a.png"}}) == std::unexpected(VfsError::Corrupt));
        CHECK(MakeAliasedMount(bk, {{"x.png", "y.png"}, {"y.png", "x.png"}}) == std::unexpected(VfsError::Corrupt));
        CHECK(MakeAliasedMount(bk, {{"x.png", "y.png"}, {"y.png", "z.png"}, {"z.png", "x.png"}}) ==
              std::unexpected(VfsError::Corrupt));
        CHECK(MakeAliasedMount(bk, {{"b.png", "missing.png"}}) == std::unexpected(VfsError::Corrupt));
        CHECK(MakeAliasedMount(bk, {{"b.png", "dir"}}) == std::unexpected(VfsError::Corrupt));
        CHECK(MakeAliasedMount(bk, {})->get() == bk.get());
        Vfs ch;
        ch.Add(*MakeAliasedMount(bk, {{"c.png", "b.png"}, {"b.png", "a.png"}}), 20);
        CHECK((ReadAll(ch, "c.png") == "A" && ReadAll(ch, "b.png") == "A"));
    }
}

TEST_CASE("vfs_assets: off-main-thread 128 MiB streaming, zstd roundtrip/bomb cap, AssetSystem, and provenance") {
    JobSystem jobs{3};

    // 1. 128 MiB streaming off main thread.
    {
        constexpr u64 kLarge = u64{128} * 1024 * 1024;
        const auto main_tid = std::this_thread::get_id();
        std::atomic<bool> saw_main_src{false};
        std::atomic<bool> saw_main_cb{false};
        std::atomic<bool> bad_pat{false};
        std::atomic<bool> done{false};
        std::atomic<u64> chunks{0u};
        std::atomic<u64> bytes{0u};
        std::atomic<u64> reported{0u};

        class LargeSrc final : public ByteSource {
        public:
            LargeSrc(u64 sz, std::thread::id mt, std::atomic<bool>& sm) : m_sz(sz), m_mt(mt), m_sm(sm) {}
            u64 size() const noexcept override { return m_sz; }
            std::expected<usize, ReadError> ReadAt(u64 off, MutByteSpan out) const override {
                if (std::this_thread::get_id() == m_mt) m_sm.store(true, std::memory_order_relaxed);
                if (off > m_sz) return std::unexpected(ReadError::OutOfRange);
                const usize n = static_cast<usize>(std::min<u64>(out.size(), m_sz - off));
                if (n > 0u) std::memset(out.data(), static_cast<u8>((off >> 16u) ^ 0x5Au), n);
                return n;
            }
            u64 m_sz;
            std::thread::id m_mt;
            std::atomic<bool>& m_sm;
        };
        class LargeMount final : public Mount {
        public:
            LargeMount(u64 sz, std::thread::id mt, std::atomic<bool>& sm) : m_sz(sz), m_mt(mt), m_sm(sm) {}
            std::expected<EntryInfo, VfsError> Stat(std::string_view p) const override {
                return p == "big_stream.bin" ? std::expected<EntryInfo, VfsError>{EntryInfo{m_sz, false}}
                                             : std::unexpected(VfsError::NotFound);
            }
            std::expected<std::unique_ptr<ByteSource>, VfsError> Open(std::string_view p) const override {
                return p == "big_stream.bin"
                           ? std::expected<std::unique_ptr<ByteSource>, VfsError>{std::make_unique<LargeSrc>(m_sz, m_mt,
                                                                                                             m_sm)}
                           : std::unexpected(VfsError::NotFound);
            }
            std::expected<std::vector<DirEntry>, VfsError> List(std::string_view) const override {
                return std::vector<DirEntry>{};
            }
            u64 m_sz;
            std::thread::id m_mt;
            std::atomic<bool>& m_sm;
        };

        AsyncVFS avfs{jobs};
        avfs.AddMount(std::make_shared<LargeMount>(kLarge, main_tid, saw_main_src), 0);
        avfs.StreamAsync(
            "big_stream.bin", usize{1024} * 1024u,
            [&](u64 off, ByteSpan ch) {
                if (std::this_thread::get_id() == main_tid) saw_main_cb.store(true, std::memory_order_relaxed);
                const byte exp = static_cast<byte>((off >> 16u) ^ 0x5Au);
                if (ch.empty() || ch.front() != exp || ch.back() != exp) bad_pat.store(true, std::memory_order_relaxed);
                chunks.fetch_add(1u, std::memory_order_relaxed);
                bytes.fetch_add(ch.size(), std::memory_order_relaxed);
                return true;
            },
            [&](Expected<u64, VfsError> tot) {
                if (tot) reported.store(*tot, std::memory_order_release);
                done.store(true, std::memory_order_release);
            });
        while (!done.load(std::memory_order_acquire)) std::this_thread::yield();
        avfs.WaitAll();
        CHECK((!saw_main_src.load() && !saw_main_cb.load() && !bad_pat.load() && chunks.load() == 128u &&
               bytes.load() == kLarge && reported.load() == kLarge));
    }

    // 2. Zstd roundtrip (+3 and -2) & zip-bomb cap.
    {
        std::vector<byte> plain(usize{1024} * 1024u);
        for (usize i = 0u; i < plain.size(); ++i) plain[i] = static_cast<byte>(i % 13u);
        auto c3 = ZstdCompress(plain, 3);
        auto cm2 = ZstdCompress(plain, -2);
        REQUIRE((c3 && cm2 && c3->size() < plain.size() / 10u));
        CHECK((ZstdDecompress(*c3, plain.size()) == plain && ZstdDecompress(*cm2, plain.size()) == plain &&
               ZstdDecompress(*c3, usize{64} * 1024u) == std::unexpected(ZstdError::OutputTooLarge)));
    }

    // 3. AssetSystem lifecycle, dedup, custom adapter, hot-reload, InvalidatePath, InvalidateAll.
    {
        AsyncVFS avfs{jobs};
        auto mount = std::make_shared<MutableMemoryMount>();
        const auto raw = ToBytes("hello_open_asset_v1");
        mount->Set("data/greeting.txt", raw);
        mount->Set("data/greeting.zst", *ZstdCompress(raw, 3));
        mount->Set("textures/hero.png", ToBytes("hero_v1"));
        mount->Set("textures/enemy.png", ToBytes("enemy_v1"));
        mount->Set("data/my_hero.png", ToBytes("other_v1"));
        avfs.AddMount(mount, 0);

        AssetSystem store{avfs};
        static constexpr StrID kUp = "upper"_id;
        store.RegisterAdapter(kUp, [](ByteSpan b) -> Expected<AssetPayload, AssetError> {
            AssetPayload out{};
            out.format = kUp;
            out.text.resize(b.size());
            for (usize i = 0u; i < b.size(); ++i) {
                const c8 ch = static_cast<c8>(b[i]);
                out.text[i] = (ch >= 'a' && ch <= 'z') ? static_cast<c8>(ch - ('a' - 'A')) : ch;
            }
            return out;
        });

        const auto h1 = store.Request("greeting_text"_id, "data/greeting.txt", kFormatUtf8);
        const auto h2 = store.Request("greeting_text"_id, "data/greeting.txt", kFormatUtf8);
        REQUIRE((h1 == h2 && store.DispatchCount() == 1u && store.Wait(h1)));
        CHECK(store.get(h1)->text == "hello_open_asset_v1");
        const auto h3 = store.Request("greeting_text"_id, "data/greeting.txt", kFormatUtf8);
        CHECK((h3 == h1 && store.DispatchCount() == 1u));

        const auto hz = store.Request("greeting_zstd"_id, "data/greeting.zst", kFormatZstd);
        const auto hu = store.Request("greeting_upper"_id, "data/greeting.txt", kUp);
        REQUIRE((store.Wait(hz) && store.Wait(hu)));
        CHECK((store.get(hz)->bytes == raw && store.get(hu)->text == "HELLO_OPEN_ASSET_V1"));

        mount->Set("data/greeting.txt", ToBytes("hello_open_asset_v2"));
        REQUIRE((store.Invalidate("greeting_text"_id) && store.Wait(h1)));
        CHECK(store.get(h1)->text == "hello_open_asset_v2");
        store.Release(h1);
        store.Release(h2);
        CHECK(store.get(h3) != nullptr);
        store.Release(h3);
        store.Release(hz);
        store.Release(hu);
        CHECK((store.get(h3) == nullptr && store.ResidentCount() == 0u));

        // InvalidatePath (boundary suffix + host path) & InvalidateAll.
        const auto hh = store.Request("hero"_id, "textures/hero.png", kFormatUtf8);
        const auto he = store.Request("enemy"_id, "textures/enemy.png", kFormatUtf8);
        const auto ho = store.Request("other"_id, "data/my_hero.png", kFormatUtf8);
        REQUIRE((store.Wait(hh) && store.Wait(he) && store.Wait(ho)));
        mount->Set("textures/hero.png", ToBytes("hero_v2"));
        mount->Set("data/my_hero.png", ToBytes("other_v2"));
        CHECK((store.InvalidatePath("hero.png") == 1u && store.Wait(hh) && store.get(hh)->text == "hero_v2" &&
               store.get(ho)->text == "other_v1"));
        mount->Set("textures/hero.png", ToBytes("hero_v3"));
        CHECK((store.InvalidatePath("/watch/root/textures/hero.png") == 1u && store.Wait(hh) &&
               store.get(hh)->text == "hero_v3" && store.InvalidatePath("missing/file.png") == 0u));
        mount->Set("textures/enemy.png", ToBytes("enemy_v2"));
        CHECK((store.InvalidateAll() == 3u && store.Wait(hh) && store.Wait(he) && store.Wait(ho) &&
               store.get(he)->text == "enemy_v2" && store.get(ho)->text == "other_v2"));
        store.Release(hh);
        store.Release(he);
        store.Release(ho);
        CHECK(store.ResidentCount() == 0u);
    }

    // 4. ResolveProvenance uses Stat only (never Open) + AsyncVFS alias provenance & override isolation.
    {
        class StatOnlyMount final : public Mount {
        public:
            ankerl::unordered_dense::map<Str, u64> files;
            ankerl::unordered_dense::set<Str> dirs;
            mutable std::atomic<u32> stats{0u}, opens{0u};
            std::expected<EntryInfo, VfsError> Stat(std::string_view p) const override {
                stats.fetch_add(1u, std::memory_order_relaxed);
                if (const auto it = files.find(Str(p)); it != files.end()) return EntryInfo{it->second, false};
                if (dirs.contains(Str(p))) return EntryInfo{0u, true};
                return std::unexpected(VfsError::NotFound);
            }
            std::expected<std::unique_ptr<ByteSource>, VfsError> Open(std::string_view) const override {
                opens.fetch_add(1u, std::memory_order_relaxed);
                return std::unexpected(VfsError::Io);
            }
            std::expected<std::vector<DirEntry>, VfsError> List(std::string_view) const override {
                return std::vector<DirEntry>{};
            }
        };
        AsyncVFS avfs{jobs};
        auto base = std::make_shared<StatOnlyMount>();
        auto mod = std::make_shared<StatOnlyMount>();
        base->dirs.insert("data");
        base->files["data/shared.dat"] = 1024u;
        base->files["data/base_only.dat"] = 512u;
        mod->dirs.insert("data");
        mod->files["data/shared.dat"] = 2048u;
        avfs.AddMount(base, 10, "pack.base");
        avfs.AddMount(mod, 50, "pack.mod");
        CHECK((avfs.ResolveProvenance("data/shared.dat") == Opt<Str>{"pack.mod"} &&
               avfs.ResolveProvenance("data/base_only.dat") == Opt<Str>{"pack.base"} &&
               !avfs.ResolveProvenance("data") && !avfs.ResolveProvenance("data/missing.dat") &&
               base->stats.load() > 0u && mod->stats.load() > 0u && base->opens.load() == 0u &&
               mod->opens.load() == 0u));

        AsyncVFS av2{jobs};
        av2.AddMount(*MakeAliasedMount(Mem({{"assets/sprites/a.png", ToBytes("CANON")}}),
                                       {{"assets/sprites/b.png", "assets/sprites/a.png"},
                                        {"assets/sprites/c.png", "assets/sprites/a.png"}}),
                     10, "pack.remaster");
        CHECK(av2.ResolveProvenance("Assets\\Sprites\\B.PNG;1") == Opt<Str>{"pack.remaster"});
        const auto lid = av2.AddMount(Mem({{"assets/sprites/a.png", ToBytes("MOD_A")}}), 50, "mod.loose");
        CHECK((av2.ResolveProvenance("assets/sprites/a.png") == Opt<Str>{"mod.loose"} &&
               av2.ResolveProvenance("assets/sprites/b.png") == Opt<Str>{"pack.remaster"}));
        const auto rid = av2.AddMount(Mem({{"assets/sprites/a.png", ToBytes("RIVAL")}}), 50, "mod.rival");
        CHECK((!av2.ResolveProvenance("assets/sprites/a.png") && av2.RemoveMount(rid)));
        auto read_sync = [&](StrView p) {
            Str out;
            av2.ReadAsync(p, [&](AsyncVFS::ReadResult r) {
                if (r) out.assign(reinterpret_cast<const char*>(r->data()), r->size());
            });
            av2.WaitAll();
            return out;
        };
        CHECK((read_sync("assets/sprites/a.png") == "MOD_A" && read_sync("assets/sprites/b.png") == "CANON" &&
               read_sync("assets/sprites/c.png") == "CANON" && av2.RemoveMount(lid) &&
               av2.ResolveProvenance("assets/sprites/a.png") == Opt<Str>{"pack.remaster"} &&
               read_sync("assets/sprites/a.png") == "CANON"));
    }
}

TEST_CASE("StartupAssetCooker pipeline, warm cache, invalidation, mount, and audio modes") {
    using namespace core::cook;

    class MockExtractor final : public IGameAssetExtractor {
    public:
        mutable usize extract_calls = 0u;
        Str fingerprint = "fp_v1";
        std::vector<RawExtractedAsset> items;

        [[nodiscard]] StrView ExtractorId() const noexcept override { return "test.extractor"; }
        [[nodiscard]] StrView PipelineVersion() const noexcept override { return "1.0.0"; }
        [[nodiscard]] Expected<Str, Str> ComputeSourceFingerprint() const override { return fingerprint; }
        [[nodiscard]] Expected<void, Str> ExtractAssets(const AssetCallback& on_asset,
                                                        const ProgressCallback&) const override {
            ++extract_calls;
            for (const auto& item : items) {
                if (auto res = on_asset(item); !res) return res;
            }
            return {};
        }
    };

    auto make_pcm16 = [](std::initializer_list<i16> samples) {
        std::vector<byte> out;
        out.reserve(samples.size() * 2u);
        for (const i16 s : samples) {
            const auto u = static_cast<u16>(s);
            out.push_back(static_cast<byte>(u & 0xFFu));
            out.push_back(static_cast<byte>((u >> 8u) & 0xFFu));
        }
        return out;
    };

    MockExtractor ext;
    // 2x2 RGBA8 pixel-art texture: 2 opaque bright pixels, 2 transparent pixels.
    RawExtractedAsset tex{};
    tex.virtual_path = "textures/tile.rgba8";
    tex.kind = AssetKind::Texture2D;
    tex.mime_or_format = "rgba8";
    tex.width = 2u;
    tex.height = 2u;
    tex.raw_bytes = {byte{240}, byte{240}, byte{240}, byte{255}, byte{40}, byte{80}, byte{120}, byte{255},
                     byte{0},   byte{0},   byte{0},   byte{0},   byte{10}, byte{20}, byte{30},  byte{64}};
    ext.items.push_back(std::move(tex));

    RawExtractedAsset mat{};
    mat.virtual_path = "materials/water.json";
    mat.kind = AssetKind::MaterialDesc;
    mat.mime_or_format = "json";
    mat.raw_bytes = ToBytes(R"({"surface":"water","roughness":0.2,"water_foam":true})");
    ext.items.push_back(std::move(mat));

    const auto quiet_pcm = make_pcm16({1000, -1000, 2000, -2000});
    RawExtractedAsset clip{};
    clip.virtual_path = "audio/chime.pcm16";
    clip.kind = AssetKind::AudioClip;
    clip.mime_or_format = "pcm16";
    clip.sample_rate = 44100u;
    clip.channels = 1u;
    clip.raw_bytes = quiet_pcm;
    ext.items.push_back(std::move(clip));

    RawExtractedAsset tbl{};
    tbl.virtual_path = "tables/items.json";
    tbl.kind = AssetKind::DataTable;
    tbl.mime_or_format = "json";
    tbl.raw_bytes = ToBytes(R"({"z":2,"a":1})");
    ext.items.push_back(std::move(tbl));

    AudioPostProcessConfig vanilla_audio_cfg{};
    vanilla_audio_cfg.passthrough_vanilla_0lsb = true;

    StartupAssetCooker cooker;
    cooker.AddPostProcessor(std::make_unique<PixelFaithfulTexturePostProcessor>());
    cooker.AddPostProcessor(std::make_unique<SurfaceMaterialDescriptorPostProcessor>());
    cooker.AddPostProcessor(std::make_unique<AudioNormalizationPostProcessor>(vanilla_audio_cfg));
    cooker.AddPostProcessor(std::make_unique<SchemaDataTablePostProcessor>());

    // 1. Cold cook + progress callback.
    usize progress_events = 0u;
    f32 last_frac = 0.0f;
    auto cold = cooker.RunStartupCook(ext, [&](const CookProgress& p) {
        ++progress_events;
        last_frac = p.fraction;
    });
    REQUIRE(cold.has_value());
    CHECK((cold->total_assets == 4u && cold->cooked_count == 4u && cold->cache_hit_count == 0u &&
           !cold->warm_boot_fast_path && ext.extract_calls == 1u && progress_events == 4u && last_frac == 1.0f));

    // 2. Warm boot fast path (< 100 ms, 0 re-extracts) + JSON cache index round-trip.
    auto warm = cooker.RunStartupCook(ext);
    REQUIRE(warm.has_value());
    CHECK((warm->warm_boot_fast_path && warm->cooked_count == 0u && warm->cache_hit_count == 4u &&
           warm->elapsed_ms < 100.0 && ext.extract_calls == 1u));

    const Str index_json = cooker.SerializeCacheIndexJson();
    StartupAssetCooker restored;
    restored.AddPostProcessor(std::make_unique<PixelFaithfulTexturePostProcessor>());
    restored.AddPostProcessor(std::make_unique<SurfaceMaterialDescriptorPostProcessor>());
    restored.AddPostProcessor(std::make_unique<AudioNormalizationPostProcessor>(vanilla_audio_cfg));
    restored.AddPostProcessor(std::make_unique<SchemaDataTablePostProcessor>());
    REQUIRE(restored.LoadCacheIndexJson(index_json).has_value());
    auto warm2 = restored.RunStartupCook(ext);
    REQUIRE(warm2.has_value());
    CHECK((warm2->warm_boot_fast_path && warm2->cache_hit_count == 4u && warm2->elapsed_ms < 100.0 &&
           ext.extract_calls == 1u));

    // 3. Read-only legacy-cooked/ mount + overlay override precedence without mutating cooked data.
    auto cooked_mount = restored.BuildReadOnlyMount();
    REQUIRE(cooked_mount != nullptr);
    Vfs vfs;
    (void)vfs.Add(cooked_mount, 0);
    CHECK(ReadAll(vfs, "legacy-cooked/tables/items.json") == R"({"a":1,"z":2})");

    // Verify 0-LSB vanilla audio passthrough is bit-exact.
    auto audio_src = vfs.Open("legacy-cooked/audio/chime.pcm16");
    REQUIRE(audio_src.has_value());
    std::vector<byte> cooked_audio(static_cast<usize>((*audio_src)->size()));
    REQUIRE((*audio_src)->ReadAt(0u, cooked_audio).has_value());
    CHECK(cooked_audio == quiet_pcm);

    // Higher-priority project:// / mod:// overlay overrides without mutating legacy-cooked mount.
    (void)vfs.Add(Mem({{"legacy-cooked/tables/items.json", ToBytes(R"({"mod":true})")}}), 100);
    CHECK(ReadAll(vfs, "legacy-cooked/tables/items.json") == R"({"mod":true})");
    auto base_open = cooked_mount->Open("legacy-cooked/tables/items.json");
    REQUIRE(base_open.has_value());
    Str base_str(static_cast<usize>((*base_open)->size()), '\0');
    REQUIRE((*base_open)->ReadAt(0u, std::as_writable_bytes(std::span{base_str})).has_value());
    CHECK(base_str == R"({"a":1,"z":2})");

    // 4. Single-stage config-hash invalidation: changing only Texture2D stage re-cooks only Texture2D.
    PixelTextureConfig premul_cfg{};
    premul_cfg.premultiply_alpha = true;
    cooker.ClearPostProcessors();
    cooker.AddPostProcessor(std::make_unique<PixelFaithfulTexturePostProcessor>(premul_cfg));
    cooker.AddPostProcessor(std::make_unique<SurfaceMaterialDescriptorPostProcessor>());
    cooker.AddPostProcessor(std::make_unique<AudioNormalizationPostProcessor>(vanilla_audio_cfg));
    cooker.AddPostProcessor(std::make_unique<SchemaDataTablePostProcessor>());
    auto partial = cooker.RunStartupCook(ext);
    REQUIRE(partial.has_value());
    CHECK((!partial->warm_boot_fast_path && partial->cooked_count == 1u && partial->cache_hit_count == 3u));

    // 5. Studio InspectCatalogJson + RecookAsset + normalized audio mode.
    const Str catalog_json = cooker.InspectCatalogJson();
    CHECK((catalog_json.find("\"asset_count\":4") != Str::npos &&
           catalog_json.find("textures/tile.rgba8") != Str::npos &&
           catalog_json.find("pixel_faithful_texture") != Str::npos));

    AudioPostProcessConfig norm_audio_cfg{};
    norm_audio_cfg.passthrough_vanilla_0lsb = false;
    norm_audio_cfg.target_peak_dbfs = -1.0f;
    cooker.ClearPostProcessors();
    cooker.AddPostProcessor(std::make_unique<AudioNormalizationPostProcessor>(norm_audio_cfg));
    auto recooked = cooker.RecookAsset(ext, "audio/chime.pcm16", true);
    REQUIRE(recooked.has_value());
    CHECK(recooked->metadata.at("audio_mode") == "normalized");
    auto norm_mount = cooker.BuildReadOnlyMount();
    REQUIRE(norm_mount != nullptr);
    auto norm_src = norm_mount->Open("legacy-cooked/audio/chime.pcm16");
    REQUIRE(norm_src.has_value());
    std::vector<byte> norm_bytes(static_cast<usize>((*norm_src)->size()));
    REQUIRE((*norm_src)->ReadAt(0u, norm_bytes).has_value());
    CHECK(norm_bytes != quiet_pcm);
}

TEST_CASE("core::Blake3 matches official test vectors across standard, keyed, derive_key, XOF, and streaming") {
    constexpr StrView kOfficialKey = "whats the Elvish word for friend";
    constexpr StrView kOfficialCtx = "BLAKE3 2019-12-27 16:29:52 test vectors context";
    Blake3Digest key{};
    REQUIRE(kOfficialKey.size() == key.size());
    std::memcpy(key.data(), kOfficialKey.data(), key.size());

    struct VectorCase {
        usize len;
        StrView hash_hex;
        StrView keyed_hex;
        StrView derive_hex;
        StrView xof_block2_hex;
    };
    const std::array<VectorCase, 15u> k_vectors{{
        {0u, "af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9adc112b7cc9a93cae41f3262",
         "92b2b75604ed3c761f9d6f62392c8a9227ad0ea3f09573e783f1498a4ed60d26",
         "2cc39783c223154fea8dfb7c1b1660f2ac2dcbd1c1de8277b0b0dd39b7e50d7d",
         "26f5487789e8f660afe6c99ef9e0c52b92e7393024a80459cf91f476f9ffdbda"},
        {1u, "2d3adedff11b61f14c886e35afa036736dcd87a74d27b5c1510225d0f592e213",
         "6d7878dfff2f485635d39013278ae14f1454b8c0a3a2d34bc1ab38228a80c95b",
         "b3e2e340a117a499c6cf2398a19ee0d29cca2bb7404c73063382693bf66cb06c",
         "358ad4d79f97b47c3d5e79f179df87a3b9776ef8325f8329886ba42f07fb138b"},
        {2u, "7b7015bb92cf0b318037702a6cdd81dee41224f734684c2c122cd6359cb1ee63",
         "5392ddae0e0a69d5f40160462cbd9bd889375082ff224ac9c758802b7a6fd20a",
         "1f166565a7df0098ee65922d7fea425fb18b9943f19d6161e2d17939356168e6",
         "faac61659ef86523aa16517f87cb5f1340e723756ab65efb2f91964e14391de2"},
        {3u, "e1be4d7a8ab5560aa4199eea339849ba8e293d55ca0a81006726d184519e647f",
         "39e67b76b5a007d4921969779fe666da67b5213b096084ab674742f0d5ec62b9",
         "440aba35cb006b61fc17c0529255de438efc06a8c9ebf3f2ddac3b5a86705797",
         "9454b7e9996de4900c8e723512883f93f4345f8a58bfe64ee38d3ad71ab02776"},
        {63u, "e9bc37a594daad83be9470df7f7b3798297c3d834ce80ba85d6e207627b7db7b",
         "bb1eb5d4afa793c1ebdd9fb08def6c36d10096986ae0cfe148cd101170ce37ae",
         "b6451e30b953c206e34644c6803724e9d2725e0893039cfc49584f991f451af3",
         "bf4687093b5352f04e4a4570fba233164e6acc36900e35d185886a827f7ea9bd"},
        {64u, "4eed7141ea4a5cd4b788606bd23f46e212af9cacebacdc7d1f4c6dc7f2511b98",
         "ba8ced36f327700d213f120b1a207a3b8c04330528586f414d09f2f7d9ccb7e6",
         "a5c4a7053fa86b64746d4bb688d06ad1f02a18fce9afd3e818fefaa7126bf73e",
         "2b7fbb5b97592d46ffe3e05a6a9b592e2949c74160e4674301bc3f97e04903f8"},
        {65u, "de1e5fa0be70df6d2be8fffd0e99ceaa8eb6e8c93a63f2d8d1c30ecb6b263dee",
         "c0a4edefa2d2accb9277c371ac12fcdbb52988a86edc54f0716e1591b4326e72",
         "51fd05c3c1cfbc8ed67d139ad76f5cf8236cd2acd26627a30c104dfd9d3ff8a8",
         "13b3a227faaaaf7757cc95b4e87a49be3b8a270a12020233509b1c3632b3485e"},
        {1023u, "10108970eeda3eb932baac1428c7a2163b0e924c9a9e25b35bba72b28f70bd11",
         "c951ecdf03288d0fcc96ee3413563d8a6d3589547f2c2fb36d9786470f1b9d6e",
         "74a16c1c3d44368a86e1ca6df64be6a2f64cce8f09220787450722d85725dea5",
         "9c56778957d870eb9717b57ea3d9fb68d1b55127bba6a906a4a24bbd5acb2d12"},
        {1024u, "42214739f095a406f3fc83deb889744ac00df831c10daa55189b5d121c855af7",
         "75c46f6f3d9eb4f55ecaaee480db732e6c2105546f1e675003687c31719c7ba4",
         "7356cd7720d5b66b6d0697eb3177d9f8d73a4a5c5e968896eb6a689684302706",
         "756f6eeae7883b446b70ebb144527c2075ab8ab204c0086bb22b7c93d465efc5"},
        {1025u, "d00278ae47eb27b34faecf67b4fe263f82d5412916c1ffd97c8cb7fb814b8444",
         "357dc55de0c7e382c900fd6e320acc04146be01db6a8ce7210b7189bd664ea69",
         "effaa245f065fbf82ac186839a249707c3bddf6d3fdda22d1b95a3c970379bcb",
         "e332b0ef84b409108cda080e6269ed4b3e2c3f7d722aa4cdc98d16deb554e562"},
        {2048u, "e776b6028c7cd22a4d0ba182a8bf62205d2ef576467e838ed6f2529b85fba24a",
         "879cf1fa2ea0e79126cb1063617a05b6ad9d0b696d0d757cf053439f60a99dd1",
         "7b2945cb4fef70885cc5d78a87bf6f6207dd901ff239201351ffac04e1088a23",
         "64d063f23f6f1e32e12958ba5cfeb1bf618ad094266d4fc3c968c2088f677454"},
        {2049u, "5f4d72f40d7a5f82b15ca2b2e44b1de3c2ef86c426c95c1af0b6879522563030",
         "9f29700902f7c86e514ddc4df1e3049f258b2472b6dd5267f61bf13983b78dd5",
         "2ea477c5515cc3dd606512ee72bb3e0e758cfae7232826f35fb98ca1bcbdf273",
         "aae98764ca468962b5c2ec92f0c74eb5448d519713e09413719431c802f948dd"},
        {3072u, "b98cb0ff3623be03326b373de6b9095218513e64f1ee2edd2525c7ad1e5cffd2",
         "044a0e7b172a312dc02a4c9a818c036ffa2776368d7f528268d2e6b5df191770",
         "050df97f8c2ead654d9bb3ab8c9178edcd902a32f8495949feadcc1e0480c46b",
         "4d120258506341a6d802857322fbd20d3e5dae05b95c88793fa83db1cb08e7d8"},
        {4096u, "015094013f57a5277b59d8475c0501042c0b642e531b0a1c8f58d2163229e969",
         "befc660aea2f1718884cd8deb9902811d332f4fc4a38cf7c7300d597a081bfc0",
         "1e0d7f3db8c414c97c6307cbda6cd27ac3b030949da8e23be1a1a924ad2f25b9",
         "7d85c298f4f0ff4d9438aef948335612ae921e76d411c3a9111df62d27eaf871"},
        {102400u, "bc3e3d41a1146b069abffad3c0d44860cf664390afce4d9661f7902e7943e085",
         "1c35d1a5811083fd7119f5d5d1ba027b4d01c0c6c49fb6ff2cf75393ea5db4a7",
         "4652cff7a3f385a6103b5c260fc1593e13c778dbe608efb092fe7ee69df6e9c6",
         "745f0601156c3596cb75065a9c57f35585a52e1ac70f69131c23d611ce11ee4a"},
    }};

    for (const auto& tc : k_vectors) {
        std::vector<byte> input(tc.len);
        for (usize i = 0u; i < tc.len; ++i) {
            input[i] = static_cast<byte>(i % 251u);
        }
        CHECK(Blake3::Hex(input) == tc.hash_hex);
        CHECK(Blake3::FormatHex(Blake3::KeyedHash(key, input)) == tc.keyed_hex);
        CHECK(Blake3::FormatHex(Blake3::DeriveKeyHash(kOfficialCtx, input)) == tc.derive_hex);

        // Verify incremental arbitrary-chunk streaming and XOF output past block 0.
        Blake3 stream{};
        usize pos = 0u;
        constexpr std::array<usize, 4u> kSteps{1u, 17u, 64u, 333u};
        usize step_idx = 0u;
        while (pos < input.size()) {
            const usize n = std::min(kSteps[step_idx++ % kSteps.size()], input.size() - pos);
            stream.Update(ByteSpan{input.data() + pos, n});
            pos += n;
        }
        CHECK(stream.FinalizeHex() == tc.hash_hex);

        std::array<u8, 96u> xof{};
        stream.FinalizeXof(xof);
        Blake3Digest block2{};
        std::memcpy(block2.data(), xof.data() + 64u, 32u);
        CHECK(Blake3::FormatHex(block2) == tc.xof_block2_hex);
    }
}

TEST_CASE("StartupAssetCooker OBCK v2 binary cache round-trip, compactness, and corrupt-blob rejection") {
    using namespace core::cook;

    class BlobExtractor final : public IGameAssetExtractor {
    public:
        mutable usize extract_calls = 0u;
        std::vector<RawExtractedAsset> items;

        [[nodiscard]] StrView ExtractorId() const noexcept override { return "bin.extractor"; }
        [[nodiscard]] StrView PipelineVersion() const noexcept override { return "2.0.0"; }
        [[nodiscard]] Expected<Str, Str> ComputeSourceFingerprint() const override { return Str{"fp_bin_v2"}; }
        [[nodiscard]] Expected<void, Str> ExtractAssets(const AssetCallback& on_asset,
                                                        const ProgressCallback&) const override {
            ++extract_calls;
            for (const auto& item : items) {
                if (auto res = on_asset(item); !res) return res;
            }
            return {};
        }
    };

    BlobExtractor ext;
    RawExtractedAsset tex{};
    tex.virtual_path = "textures/hero.rgba8";
    tex.kind = AssetKind::Texture2D;
    tex.mime_or_format = "rgba8";
    tex.width = 16u;
    tex.height = 16u;
    tex.raw_bytes.resize(16u * 16u * 4u);
    for (usize i = 0u; i < tex.raw_bytes.size(); ++i) {
        tex.raw_bytes[i] = static_cast<byte>((i * 37u + 13u) & 0xFFu);
    }
    ext.items.push_back(std::move(tex));

    RawExtractedAsset tbl{};
    tbl.virtual_path = "tables/skills.json";
    tbl.kind = AssetKind::DataTable;
    tbl.mime_or_format = "json";
    tbl.raw_bytes = ToBytes(R"({"fire":10,"ice":20})");
    ext.items.push_back(std::move(tbl));

    StartupAssetCooker cooker;
    cooker.AddPostProcessor(std::make_unique<PixelFaithfulTexturePostProcessor>());
    cooker.AddPostProcessor(std::make_unique<SchemaDataTablePostProcessor>());
    auto cold = cooker.RunStartupCook(ext);
    REQUIRE((cold.has_value() && cold->cooked_count == 2u && ext.extract_calls == 1u));

    const Str json_blob = cooker.SerializeCacheIndexJson();
    const std::vector<byte> bin_blob = cooker.SerializeCacheIndexBinary();
    REQUIRE(bin_blob.size() >= 48u);
    CHECK(
        (bin_blob[0] == byte{'O'} && bin_blob[1] == byte{'B'} && bin_blob[2] == byte{'C'} && bin_blob[3] == byte{'K'}));
    // Binary format eliminates 2x hex expansion on binary texture blobs.
    CHECK(bin_blob.size() < json_blob.size());

    // Clean round-trip restores warm boot fast path with zero re-extracts and bit-exact mount data.
    StartupAssetCooker restored;
    restored.AddPostProcessor(std::make_unique<PixelFaithfulTexturePostProcessor>());
    restored.AddPostProcessor(std::make_unique<SchemaDataTablePostProcessor>());
    REQUIRE(restored.LoadCacheIndexBinary(bin_blob).has_value());
    auto warm = restored.RunStartupCook(ext);
    REQUIRE(warm.has_value());
    CHECK((warm->warm_boot_fast_path && warm->cooked_count == 0u && warm->cache_hit_count == 2u &&
           ext.extract_calls == 1u));
    auto mount = restored.BuildReadOnlyMount();
    REQUIRE(mount != nullptr);
    auto opened = mount->Open("legacy-cooked/tables/skills.json");
    REQUIRE(opened.has_value());
    Str content(static_cast<usize>((*opened)->size()), '\0');
    REQUIRE((*opened)->ReadAt(0u, std::as_writable_bytes(std::span{content})).has_value());
    CHECK(content == R"({"fire":10,"ice":20})");

    // Corrupt-blob rejection matrix (truncated, bad magic, wrong version, bit-flip, tampered payload).
    StartupAssetCooker probe;
    CHECK_FALSE(probe.LoadCacheIndexBinary(ByteSpan{bin_blob.data(), 10u}).has_value());

    auto bad_magic = bin_blob;
    bad_magic[0] = byte{'X'};
    CHECK_FALSE(probe.LoadCacheIndexBinary(bad_magic).has_value());

    auto bad_checksum = bin_blob;
    bad_checksum[bad_checksum.size() - 1u] ^= byte{0x01u};
    CHECK_FALSE(probe.LoadCacheIndexBinary(bad_checksum).has_value());

    auto flipped_body = bin_blob;
    flipped_body[20u] ^= byte{0x80u};
    CHECK_FALSE(probe.LoadCacheIndexBinary(flipped_body).has_value());

    // Re-signed blob with unsupported version must still fail validation cleanly.
    auto bad_ver = bin_blob;
    bad_ver[4u] = byte{99u};
    const Blake3Digest bad_ver_hash = Blake3::Hash(ByteSpan{bad_ver.data(), bad_ver.size() - kBlake3DigestSize});
    std::memcpy(bad_ver.data() + bad_ver.size() - kBlake3DigestSize, bad_ver_hash.data(), kBlake3DigestSize);
    CHECK_FALSE(probe.LoadCacheIndexBinary(bad_ver).has_value());

    // Failed load does not clobber an already loaded cooker.
    CHECK_FALSE(restored.LoadCacheIndexBinary(flipped_body).has_value());
    CHECK(restored.InspectCatalog().size() == 2u);
}

TEST_CASE("ChunkedRangeSource streams on-demand chunks with LRU caching and boundary reads") {
    constexpr usize kTotalBytes = 1000u;
    constexpr usize kChunkBytes = 256u;
    std::vector<byte> backing(kTotalBytes);
    for (usize i = 0u; i < kTotalBytes; ++i) {
        backing[i] = static_cast<byte>((i * 31u + 7u) & 0xFFu);
    }

    usize fetch_calls = 0u;
    bool fail_next = false;
    io::ChunkedRangeSource source(
        kTotalBytes,
        [&](u64 offset, MutByteSpan out) -> Expected<usize, io::ReadError> {
            if (fail_next) return std::unexpected(io::ReadError::SourceFailed);
            if (offset >= backing.size()) return std::unexpected(io::ReadError::OutOfRange);
            const usize avail = std::min<usize>(out.size(), backing.size() - static_cast<usize>(offset));
            std::memcpy(out.data(), backing.data() + offset, avail);
            ++fetch_calls;
            return avail;
        },
        kChunkBytes, 2u);

    CHECK(source.size() == kTotalBytes);
    CHECK(source.ChunkSize() == kChunkBytes);

    // Cross-chunk read spanning chunks 0 and 1 (only 2 chunks fetched, not all 4).
    std::vector<byte> span_buf(64u);
    const auto n1 = source.ReadAt(240u, MutByteSpan{span_buf});
    REQUIRE(n1.has_value());
    CHECK(*n1 == 64u);
    CHECK(std::memcmp(span_buf.data(), backing.data() + 240u, 64u) == 0);
    CHECK(fetch_calls == 2u);

    // Repeated read inside cached chunk 1 hits LRU cache (0 additional fetches).
    std::vector<byte> hit_buf(32u);
    const auto n2 = source.ReadAt(260u, MutByteSpan{hit_buf});
    REQUIRE(n2.has_value());
    CHECK(*n2 == 32u);
    CHECK(std::memcmp(hit_buf.data(), backing.data() + 260u, 32u) == 0);
    CHECK(fetch_calls == 2u);
    CHECK(source.Stats().chunk_hits == 1u);
    CHECK(source.Stats().chunk_misses == 2u);
    CHECK(source.Stats().bytes_fetched == 512u);

    // Tail read past chunk 3 clamps at EOF and evicts LRU chunk 0 (cache capacity = 2).
    std::vector<byte> tail_buf(64u);
    const auto n3 = source.ReadAt(980u, MutByteSpan{tail_buf});
    REQUIRE(n3.has_value());
    CHECK(*n3 == 20u);
    CHECK(std::memcmp(tail_buf.data(), backing.data() + 980u, 20u) == 0);
    CHECK(source.Stats().cached_chunks == 2u);

    // Out-of-range offset and fetch error propagation.
    CHECK(source.ReadAt(kTotalBytes + 1u, MutByteSpan{hit_buf}) == std::unexpected(io::ReadError::OutOfRange));
    fail_next = true;
    CHECK(source.ReadAt(512u, MutByteSpan{hit_buf}) == std::unexpected(io::ReadError::SourceFailed));
}

TEST_CASE("RemoteRangeDiscSource fetches inclusive 256 KiB ranges and caches only complete chunks") {
    constexpr usize kChunk = 256u * kBytesPerKiB;
    constexpr usize kSize = kChunk + 2u;
    const Str sha(kSha256HexLength, 'a');
    usize requests = 0u;
    auto disc = RemoteRangeDiscSource::Connect(
        "http://origin/base/", [&](StrView url, Opt<HttpByteRange> range) -> Expected<HttpRangeResponse, ReadError> {
            if (!range) {
                CHECK(url == "http://origin/base/api/v1/disc/info");
                return HttpRangeResponse{200u,
                                         ToBytes(R"({"size":262146,"sector_size":2048,"sha256":")" + sha + R"("})")};
            }
            ++requests;
            CHECK(url == "http://origin/base/api/v1/disc/range");
            if (range->first == 0u) {
                CHECK(range->last == kChunk - 1u);
                return HttpRangeResponse{206u, std::vector<byte>(kChunk, byte{'x'})};
            }
            CHECK(range->first == kChunk);
            CHECK(range->last == kSize - 1u);
            return HttpRangeResponse{206u, ToBytes(requests == 2u ? "y" : "yz")};
        });
    REQUIRE(disc);
    CHECK((*disc)->size() == kSize);
    CHECK((*disc)->SectorSize() == 2048u);
    CHECK((*disc)->SHA256() == sha);
    CHECK(requests == 0u);
    std::array<byte, 3> buffer{};
    CHECK((*disc)->ReadAt(kChunk - 1u, buffer) == std::unexpected(ReadError::SourceFailed));
    REQUIRE((*disc)->ReadAt(kChunk - 1u, buffer) == buffer.size());
    CHECK(std::ranges::equal(buffer, ToBytes("xyz")));
    CHECK((*disc)->ReadAt(kChunk, buffer) == 2u);
    CHECK(requests == 3u);
    const auto stats = (*disc)->Stats();
    CHECK(stats.chunk_hits == 2u);
    CHECK(stats.chunk_misses == 2u);
    CHECK(stats.bytes_fetched == kSize);
}

TEST_CASE("RemoteVfsMount lists a canonical index and fetches files only when read") {
    usize requests = 0u;
    auto mount = RemoteVfsMount::Connect(
        "http://origin", [&](StrView url, Opt<HttpByteRange> range) -> Expected<HttpRangeResponse, ReadError> {
            if (!range) {
                CHECK(url == "http://origin/api/v1/vfs/index");
                return HttpRangeResponse{200u, ToBytes(R"({"entries":[
                {"path":"empty","size":0,"directory":true},
                {"path":"data/ui/title text","size":3,"directory":false}]})")};
            }
            ++requests;
            CHECK(url == "http://origin/api/v1/vfs/data/ui/title%20text");
            CHECK(range->first == 0u);
            CHECK(range->last == 2u);
            return HttpRangeResponse{200u, ToBytes("abc")};
        });
    REQUIRE(mount);
    CHECK(Lists((*mount)->List(""), {{"data", true}, {"empty", true}}));
    CHECK(Lists((*mount)->List("EMPTY/"), {}));
    CHECK(Lists((*mount)->List("Data/UI"), {{"title text", false}}));
    const auto stat = (*mount)->Stat("data/ui/title text");
    REQUIRE(stat);
    CHECK(stat->size == 3u);
    CHECK((*mount)->Open("missing") == std::unexpected(VfsError::NotFound));
    for (const StrView path : {"../secret", "a\\..\\secret", "/root", "C:/file", "%2e%2e/file", "a/%252f"}) {
        CHECK((*mount)->Open(path) == std::unexpected(VfsError::InvalidPath));
        CHECK((*mount)->Stat(path) == std::unexpected(VfsError::InvalidPath));
        CHECK((*mount)->List(path) == std::unexpected(VfsError::InvalidPath));
    }
    auto file = (*mount)->Open("DATA\\ui/./Title Text");
    REQUIRE(file);
    CHECK(requests == 0u);
    std::array<byte, 2> buffer{};
    REQUIRE((*file)->ReadAt(1u, buffer) == buffer.size());
    CHECK(std::ranges::equal(buffer, ToBytes("bc")));
    REQUIRE((*file)->ReadAt(0u, buffer) == buffer.size());
    CHECK(std::ranges::equal(buffer, ToBytes("ab")));
    CHECK(requests == 1u);
}

TEST_CASE("RemoteVfsMount rejects malformed and ambiguous indexes before publishing") {
    const auto connect = [](StrView index) {
        return RemoteVfsMount::Connect("http://origin", [index](StrView, Opt<HttpByteRange> range) {
            CHECK_FALSE(range);
            return HttpRangeResponse{200u, ToBytes(index)};
        });
    };
    CHECK(connect(R"([{"path":"a/../b","size":1,"directory":false}])") == std::unexpected(VfsError::InvalidPath));
    CHECK(connect(R"([{"path":"%2E%2E/b","size":0,"directory":true}])") == std::unexpected(VfsError::InvalidPath));
    CHECK(connect(R"([{"path":"a","size":-1,"directory":false}])") == std::unexpected(VfsError::Corrupt));
    CHECK(connect(R"([{"path":"A","size":1,"directory":false},{"path":"a/b","size":2,"directory":false}])") ==
          std::unexpected(VfsError::Ambiguous));
}

TEST_CASE("RemoteRangeDiscSource and RemoteVfsMount accept total_bytes/etag disc info and files VFS index") {
    constexpr usize kChunk = 256u * kBytesPerKiB;
    constexpr u64 kDiscBytes = u64{kChunk} * 128u; // 128 chunks (> old 64-chunk cap, fits inside 512-chunk cache)
    usize range_requests = 0u;

    auto disc = RemoteRangeDiscSource::Connect(
        "http://origin", [&](StrView url, Opt<HttpByteRange> range) -> Expected<HttpRangeResponse, ReadError> {
            if (!range) {
                CHECK(url == "http://origin/api/v1/disc/info");
                return HttpRangeResponse{
                    200u,
                    ToBytes(
                        R"({"total_bytes":33554432,"sector_size":2352,"etag":"disc-etag-01","serial":"DISC-00001"})"),
                };
            }
            ++range_requests;
            const auto len = static_cast<usize>(range->last - range->first + 1u);
            return HttpRangeResponse{206u, std::vector<byte>(len, byte{0x5Au})};
        });
    REQUIRE(disc);
    CHECK((*disc)->size() == kDiscBytes);
    CHECK((*disc)->SectorSize() == 2352u);
    CHECK((*disc)->SHA256() == "disc-etag-01");

    // Touch 96 distinct non-sequential chunks twice: all 96 stay resident in the 512-chunk LRU with zero re-fetches.
    std::array<byte, 16u> scratch{};
    for (u64 i = 0u; i < 96u; ++i) {
        const u64 offset = ((i * 7u) % 96u) * kChunk;
        REQUIRE((*disc)->ReadAt(offset, scratch) == scratch.size());
    }
    const usize fetches_after_first_pass = range_requests;
    CHECK(fetches_after_first_pass == 96u);
    for (u64 i = 0u; i < 96u; ++i) {
        const u64 offset = ((i * 7u) % 96u) * kChunk;
        REQUIRE((*disc)->ReadAt(offset, scratch) == scratch.size());
    }
    CHECK(range_requests == fetches_after_first_pass);
    CHECK((*disc)->Stats().chunk_hits == 96u);

    // Explicit malformed sha256 must still be rejected even when etag/serial are present.
    auto bad_sha = RemoteRangeDiscSource::Connect("http://origin-bad-sha", [](StrView, Opt<HttpByteRange>) {
        return HttpRangeResponse{
            200u, ToBytes(R"({"total_bytes":4096,"sector_size":2048,"sha256":"not-hex","etag":"valid-etag"})")};
    });
    CHECK(bad_sha == std::unexpected(VfsError::Corrupt));

    // Serial fallback works when neither sha256 nor etag is supplied.
    auto serial_only = RemoteRangeDiscSource::Connect("http://origin-serial", [](StrView, Opt<HttpByteRange>) {
        return HttpRangeResponse{200u, ToBytes(R"({"total_bytes":4096,"sector_size":2352,"serial":"DISC-00001"})")};
    });
    REQUIRE(serial_only);
    CHECK((*serial_only)->SHA256() == "DISC-00001");

    // Two Connect calls to the same normalized URL share one LRU cache (0 duplicate range fetches)
    // and cleanly expire when the last shared_ptr handle releases.
    usize shared_info_calls = 0u;
    usize shared_range_calls = 0u;
    auto shared_transport = [&](StrView, Opt<HttpByteRange> range) -> Expected<HttpRangeResponse, ReadError> {
        if (!range) {
            ++shared_info_calls;
            return HttpRangeResponse{200u,
                                     ToBytes(R"({"total_bytes":524288,"sector_size":2352,"etag":"shared-etag"})")};
        }
        ++shared_range_calls;
        const auto len = static_cast<usize>(range->last - range->first + 1u);
        return HttpRangeResponse{206u, std::vector<byte>(len, byte{0x3Cu})};
    };
    {
        auto first = RemoteRangeDiscSource::Connect("http://origin-shared/", shared_transport);
        REQUIRE(first);
        auto second = RemoteRangeDiscSource::Connect("http://origin-shared", shared_transport);
        REQUIRE(second);
        CHECK(first->get() == second->get());
        CHECK(shared_info_calls == 1u);

        std::array<byte, 32u> buf_a{};
        std::array<byte, 32u> buf_b{};
        REQUIRE((*first)->ReadAt(0u, buf_a) == buf_a.size());
        CHECK(shared_range_calls == 1u);
        REQUIRE((*second)->ReadAt(64u, buf_b) == buf_b.size());
        CHECK(shared_range_calls == 1u);
        CHECK((*second)->Stats().chunk_hits == 1u);
    }
    // After both handles release, weak_ptr expires and a subsequent Connect fetches fresh metadata.
    auto reopened = RemoteRangeDiscSource::Connect("http://origin-shared", shared_transport);
    REQUIRE(reopened);
    CHECK(shared_info_calls == 2u);

    // RemoteVfsMount accepts {"files":[]} and {"files":[{path,size}]} indexes.
    auto empty_mount = RemoteVfsMount::Connect("http://origin", [](StrView, Opt<HttpByteRange> range) {
        CHECK_FALSE(range);
        return HttpRangeResponse{200u, ToBytes(R"({"files":[]})")};
    });
    REQUIRE(empty_mount);
    CHECK(Lists((*empty_mount)->List(""), {}));

    auto files_mount = RemoteVfsMount::Connect(
        "http://origin", [](StrView url, Opt<HttpByteRange> range) -> Expected<HttpRangeResponse, ReadError> {
            if (!range) {
                CHECK(url == "http://origin/api/v1/vfs/index");
                return HttpRangeResponse{200u, ToBytes(R"({"files":[{"path":"packs/base.toml","size":4}]})")};
            }
            return HttpRangeResponse{200u, ToBytes("ok!\n")};
        });
    REQUIRE(files_mount);
    CHECK(Lists((*files_mount)->List("packs"), {{"base.toml", false}}));
    auto opened = (*files_mount)->Open("packs/base.toml");
    REQUIRE(opened);
    std::array<byte, 4u> file_buf{};
    REQUIRE((*opened)->ReadAt(0u, file_buf) == 4u);
    CHECK(std::ranges::equal(file_buf, ToBytes("ok!\n")));
}

TEST_CASE("ChunkedRangeSource enforces O(1) LRU eviction, strict random on-demand reads, and bounded sequential "
          "read-ahead") {
    constexpr u64 kDiscSize = u64{650u} * 1024u * 1024u;
    constexpr usize kChunkBytes = 64u * kBytesPerKiB;
    usize fetch_calls = 0u;
    usize max_single_fetch_bytes = 0u;
    io::ChunkedRangeSource disc(
        kDiscSize,
        [&](u64 offset, MutByteSpan out) -> Expected<usize, io::ReadError> {
            ++fetch_calls;
            max_single_fetch_bytes = std::max(max_single_fetch_bytes, out.size());
            for (usize i = 0u; i < out.size(); ++i) {
                out[i] = static_cast<byte>(((offset + i) * 1315423911ULL) >> 24u);
            }
            return out.size();
        },
        kChunkBytes, 4u, 2u);

    // 1. Strict on-demand random reads across a 650 MiB disc: zero speculative read-ahead.
    std::array<byte, 2048u> sector{};
    const std::array<u64, 5u> random_offsets{0u, 50u * 1024u * 1024u, 200u * 1024u * 1024u, 400u * 1024u * 1024u,
                                             600u * 1024u * 1024u};
    for (const u64 off : random_offsets) {
        REQUIRE(disc.ReadAt(off, sector) == sector.size());
    }
    const auto after_random = disc.Stats();
    CHECK(fetch_calls == 5u);
    CHECK(after_random.readahead_chunks == 0u);
    CHECK(after_random.bytes_fetched == 5u * kChunkBytes);
    CHECK(after_random.cached_chunks == 4u);
    CHECK(max_single_fetch_bytes == kChunkBytes);

    // 2. Sustained sequential streaming triggers tight bounded read-ahead (max 2 chunks per fetch).
    const usize calls_before_seq = fetch_calls;
    const u64 seq_base = 100u * 1024u * 1024u;
    for (u64 c = 0u; c < 6u; ++c) {
        REQUIRE(disc.ReadAt(seq_base + c * kChunkBytes, sector) == sector.size());
    }
    const auto after_seq = disc.Stats();
    CHECK(after_seq.readahead_chunks > 0u);
    CHECK(max_single_fetch_bytes == 2u * kChunkBytes);
    CHECK(fetch_calls - calls_before_seq < 6u);

    // 3. Random seek immediately resets sequential streak (zero speculative read-ahead on jump).
    const u64 ra_before_jump = after_seq.readahead_chunks;
    const u64 bytes_before_jump = after_seq.bytes_fetched;
    REQUIRE(disc.ReadAt(500u * 1024u * 1024u, sector) == sector.size());
    CHECK(disc.Stats().readahead_chunks == ra_before_jump);
    CHECK(disc.Stats().bytes_fetched == bytes_before_jump + kChunkBytes);

    // 4. Heavy churn (>300 evictions) exercises O(1) open-addressing tombstone rebuild cleanly.
    for (u64 c = 0u; c < 320u; ++c) {
        REQUIRE(disc.ReadAt((10u + c * 3u) * kChunkBytes, sector) == sector.size());
    }
    CHECK(disc.Stats().cached_chunks == 4u);
}

TEST_CASE("ChunkedRangeSource SIEVE keeps hot chunks resident across sequential scan and validates ETags") {
    constexpr usize kChunkBytes = 64u * kBytesPerKiB;
    constexpr u64 kDiscSize = u64{kChunkBytes} * 16u;
    usize fetches = 0u;
    io::ChunkedRangeSource sieve(
        kDiscSize,
        [&](u64 offset, MutByteSpan out) -> Expected<usize, io::ReadError> {
            ++fetches;
            for (usize i = 0u; i < out.size(); ++i) {
                out[i] = static_cast<byte>((offset + i) & 0xFFu);
            }
            return out.size();
        },
        kChunkBytes, 4u, 2u);

    std::array<byte, 32u> buf{};
    // Load chunk 0 and hit it so SIEVE sets visited = true; then scan 1, 2, 3, 4 (all unvisited on insert).
    REQUIRE(sieve.ReadAt(0u, buf) == buf.size());
    REQUIRE(sieve.ReadAt(0u, buf) == buf.size());
    for (u64 c = 1u; c <= 4u; ++c) {
        REQUIRE(sieve.ReadAt(c * kChunkBytes, buf) == buf.size());
    }
    const usize fetches_after_scan = fetches;
    REQUIRE(sieve.ReadAt(0u, buf) == buf.size());
    CHECK(fetches == fetches_after_scan);

    // Conditional ETag propagation: sends If-Match / If-Range and fails closed on 412 or ETag mismatch.
    bool saw_if_match = false;
    bool saw_if_range = false;
    u16 reply_status = HttpRangeResponse::kPartialContent;
    Str reply_etag = "\"etag-v1\"";
    auto disc = RemoteRangeDiscSource::ConnectConditional(
        "http://origin-etag",
        [&](StrView url, const HttpRequestOptions& req) -> Expected<HttpRangeResponse, ReadError> {
            if (!req.range) {
                CHECK(url == "http://origin-etag/api/v1/disc/info");
                return HttpRangeResponse{
                    200u, ToBytes(R"({"total_bytes":524288,"sector_size":2352,"etag":"\"etag-v1\""})"), "\"etag-v1\""};
            }
            saw_if_match = (req.if_match == "\"etag-v1\"");
            saw_if_range = (req.if_range == "\"etag-v1\"");
            const auto len = static_cast<usize>(req.range->last - req.range->first + 1u);
            if (reply_status == HttpRangeResponse::kPreconditionFailed) {
                return HttpRangeResponse{HttpRangeResponse::kPreconditionFailed, {}, reply_etag};
            }
            return HttpRangeResponse{reply_status, std::vector<byte>(len, byte{0x42u}), reply_etag};
        });
    REQUIRE(disc);
    CHECK((*disc)->ETag() == "\"etag-v1\"");
    REQUIRE((*disc)->ReadAt(0u, buf) == buf.size());
    CHECK(saw_if_match);
    CHECK(saw_if_range);
    reply_status = HttpRangeResponse::kPreconditionFailed;
    CHECK((*disc)->ReadAt(kChunkBytes * 4u, buf) == std::unexpected(ReadError::SourceFailed));
    reply_status = HttpRangeResponse::kPartialContent;
    reply_etag = "\"etag-v2\"";
    CHECK((*disc)->ReadAt(kChunkBytes * 5u, buf) == std::unexpected(ReadError::SourceFailed));
}

} // namespace
