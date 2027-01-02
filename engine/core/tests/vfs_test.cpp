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

TEST_CASE("foundation_io_path: canonical, traversal, and directory security normalization") {
    PathBuffer scratch;
    for (const auto& [in, exp] : std::array<std::pair<std::string_view, std::string_view>, 5>{{
             {"Data\\BIN//Field.DAT;1", "data/bin/field.dat"},
             {"./BIN/./WORLD00.DAT", "bin/world00.dat"},
             {"README.;1", "readme"},
             {"Field.DAT;1/.", "field.dat"},
             {"caf\xc3\xa9.TXT", "caf\xc3\xa9.txt"},
         }}) {
        CHECK(NormalizePath(in) == std::string(exp));
        CHECK(scratch.Normalize(in) == exp);
    }
    for (const auto& [in, err] : std::array<std::pair<std::string_view, PathError>, 12>{{
             {"", PathError::Empty},
             {"bin/", PathError::Empty},
             {"/bin/a", PathError::Absolute},
             {"\\bin\\a", PathError::Absolute},
             {"C:/bin/a", PathError::Absolute},
             {"../a", PathError::Traversal},
             {"bin/../../a", PathError::Traversal},
             {"bin\\..\\a", PathError::Traversal},
             {"bin/a:stream", PathError::InvalidCharacter},
             {"bin/a\nb", PathError::InvalidCharacter},
             {"bin;1/a", PathError::InvalidCharacter},
             {std::string_view("a\0b", 3u), PathError::InvalidCharacter},
         }}) {
        CHECK(NormalizePath(in) == std::unexpected(err));
        CHECK(scratch.Normalize(in) == std::unexpected(err));
    }
    const Str deep = Str(kMaxComponentSize, 'a') + "/asset.bin";
    CHECK(scratch.Normalize(deep) == deep);
    CHECK(NormalizePath(std::string(kMaxComponentSize + 1u, 'a')) == std::unexpected(PathError::TooLong));
    CHECK(NormalizePath(std::string(kMaxPathSize + 1u, 'a')) == std::unexpected(PathError::TooLong));
    CHECK((NormalizeDirectory("Data\\Bin\\") == "data/bin" &&
           NormalizeDirectory("/") == std::unexpected(PathError::Absolute) &&
           NormalizeDirectory("bin/..") == std::unexpected(PathError::Traversal)));
}

TEST_CASE("foundation_io_packages: ordering, problems, ByRequest, optional_depends, replaces") {
    using K = PackageProblem::Kind;
    const std::vector<Package> pkgs{{"fixes", {1, 2, 0}, {}, {}, {}},
                                    {"voices", {1, 0, 0}, {{"fixes", {1, 1, 0}}}, {}, {}},
                                    {"hd", {2, 0, 0}, {}, {}, {}},
                                    {"remix", {1, 0, 0}, {{"voices", {}}}, {"hd", "absent"}, {}}};
    CHECK(PlanPackages(pkgs) == std::vector<PlannedPackage>{{"fixes", 0}, {"hd", 0}, {"voices", 1}, {"remix", 2}});

    const Package pa{"a", {}, {}, {}, {}};
    CHECK(PlanPackages({pa, pa}) == std::unexpected(PackageProblem{K::DuplicateId, "a", ""}));
    CHECK(PlanPackages({{"z", {}, {{"gone", {}}}, {}, {}}}) ==
          std::unexpected(PackageProblem{K::MissingDependency, "z", "gone"}));
    CHECK(PlanPackages({{"a", {}, {{"b", {1, 3, 0}}}, {}, {}}, {"b", {1, 2, 9}, {}, {}, {}}}) ==
          std::unexpected(PackageProblem{K::VersionTooOld, "a", "b"}));
    CHECK(PlanPackages({{"a", {}, {}, {}, {"b"}}, {"b", {}, {}, {}, {}}}) ==
          std::unexpected(PackageProblem{K::Conflict, "a", "b"}));
    CHECK(PlanPackages({{"a", {}, {{"b", {}}}, {}, {}}, {"b", {}, {}, {"a"}, {}}}) ==
          std::unexpected(PackageProblem{K::Cycle, "a", ""}));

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
    uni[1].version = {1, 1, 0};
    CHECK(PlanPackages(uni, PackageOrder::ByLevel) ==
          std::unexpected(PackageProblem{K::VersionTooOld, "mod.zeta", "core.opt"}));
}

TEST_CASE("foundation_io_source: MemorySource, ReadExact, SliceSource, CompositeSource, and DevOverlay") {
    const MemorySource s6{Seq(6u, 0x10u)};
    std::array<byte, 4> out4{};
    CHECK((ReadExact(s6, 2u, out4).has_value() && out4[0] == byte{0x12u} &&
           ReadExact(s6, 3u, out4) == std::unexpected(ReadError::OutOfRange) &&
           ReadExact(ShortSource{8u, 3u}, 0u, out4) == std::unexpected(ReadError::SourceFailed)));

    const MemorySource p16{Seq(16u, 0u)};
    const SliceSource sl{p16, 4u, 8u};
    std::array<byte, 6> out6{};
    CHECK((sl.ReadAt(5u, out6) == 3u && out6[0] == byte{9u} &&
           sl.ReadAt(9u, out6) == std::unexpected(ReadError::OutOfRange)));
    CHECK_THROWS_AS((void)SliceSource(p16, 9u, 8u), std::out_of_range);
    CHECK_THROWS_AS((void)SliceSource(p16, std::numeric_limits<u64>::max(), 2u), std::out_of_range);

    const MemorySource ca{Seq(3u, 0u)};
    const MemorySource cb{Seq(4u, 3u)};
    const CompositeSource joined{{&ca, &cb}};
    std::array<byte, 7> buf{};
    CHECK((joined.size() == 7u && joined.ReadAt(0u, buf) == 7u && buf[6] == byte{6u}));
    const ShortSource huge{std::numeric_limits<u64>::max(), 0u};
    CHECK_THROWS_AS((void)CompositeSource({&ca, &huge}), std::overflow_error);

    CHECK((DevPathFor("Textures\\UI//Panel.PNG;1") == "dev/textures/ui/panel.png" &&
           DevPathFor("../secret.bin") == std::unexpected(PathError::Traversal) &&
           DevPathFor("/etc/passwd") == std::unexpected(PathError::Absolute)));
    Vfs vfs;
    vfs.Add(Mem({{"textures/a.png", ToBytes("base_a")}}), 0);
    DevOverlay ov;
    REQUIRE(ov.AttachFromRoot(vfs, Mem({{"dev/textures/a.png", ToBytes("dev_v1")}, {"ignored.txt", ToBytes("x")}})));
    CHECK((ov.Active() && ov.MountId() != 0u && ov.IsOverridden(vfs, "textures/a.png") &&
           ReadAll(vfs, "textures/a.png") == "dev_v1"));
    CHECK((ov.Detach(vfs) && !ov.Active() && ReadAll(vfs, "textures/a.png") == "base_a"));
}

TEST_CASE("foundation_io_vfs: priorities, conflicts, barriers, overlaps, slices, and aliases") {
    CHECK(MakeMemoryMount({{"BIN/A.DAT;1", ToBytes("a")}, {"bin/a.dat", ToBytes("b")}}) ==
          std::unexpected(VfsError::Ambiguous));
    CHECK(MakeMemoryMount({{"../a", ToBytes("a")}}) == std::unexpected(VfsError::InvalidPath));
    BrokenMount bm_chk;
    CHECK((bm_chk.ListFiles() == std::unexpected(VfsError::Corrupt) && !bm_chk.List("").has_value()));

    Vfs t;
    t.Add(Mem({{"BIN/A.DAT", ToBytes("base-a")}, {"bin/b.dat", ToBytes("base-b")}}), 0);
    const auto mod = t.Add(Mem({{"bin/a.dat", ToBytes("mod-a")}}), 10);
    CHECK((ReadAll(t, "Bin\\A.DAT;1") == "mod-a" && t.Stat("../bin/a.dat") == std::unexpected(VfsError::InvalidPath)));
    const Vfs snap = t;
    const auto rival = t.Add(Mem({{"bin/a.dat", ToBytes("rival")}}), 10);
    CHECK(t.Resolve("bin/a.dat") == std::unexpected(VfsError::Ambiguous));
    std::array<byte, 4> tail{};
    CHECK(t.ReadRange("bin/a.dat", 0u, tail) == std::unexpected(VfsError::Ambiguous));
    CHECK(snap.ReadRange("bin/../a.dat", 0u, tail) == std::unexpected(VfsError::InvalidPath));
    CHECK((t.Remove(rival) && t.Remove(mod) && ReadAll(t, "bin/a.dat") == "base-a" &&
           ReadAll(snap, "bin/a.dat") == "mod-a"));

    // Barrier + Overlaps + SliceMount bounds.
    Vfs bar;
    bar.Add(Mem({{"d/b", ToBytes("low")}}), 1);
    bar.Add(Mem({{"d", ToBytes("mid")}}), 2);
    bar.Add(Mem({{"d/a", ToBytes("hi")}}), 3);
    CHECK((Lists(bar.List("d"), {{"a", false}}) && bar.Open("d/b") == std::unexpected(VfsError::NotFound)));

    Vfs ov;
    const auto b = ov.Add(Mem({{"a", ToBytes("1")}, {"b/x", ToBytes("2")}}), 0);
    const auto m = ov.Add(Mem({{"a", ToBytes("5")}}), 1);
    ov.Add(Mem({{"b", ToBytes("7")}}), 2);
    CHECK(ov.Overlaps() ==
          std::vector<Vfs::Overlap>{{"a", {m, b}, m}, {"b/x", {b}, std::unexpected(VfsError::NotFound)}});

    const MemorySource arch{ToBytes("HEADERalphabeta")};
    CHECK(MakeSliceMount(arch, {{"a", 10u, 6u}}) == std::unexpected(VfsError::Corrupt));
    auto sm = MakeSliceMount(arch, {{"ENTRY/ALPHA", 6u, 5u}});
    REQUIRE(sm);
    Vfs st;
    st.Add(*sm);
    CHECK(ReadAll(st, "entry/alpha") == "alpha");
    CHECK((st.ReadRange("ENTRY/alpha;1", 3u, tail) == 2u && tail[0] == byte{'h'} && tail[1] == byte{'a'}));
    CHECK(st.ReadRange("entry/alpha", 5u, tail) == 0u);
    CHECK(st.ReadRange("entry/alpha", 6u, tail) == std::unexpected(VfsError::OutOfRange));

    // Aliases: override isolation, traversal rejection, cycle rejection.
    auto bk = Mem({{"a.png", ToBytes("A")}, {"dir/sub.png", ToBytes("S")}});
    CHECK(MakeAliasedMount(bk, {{"../escape.png", "a.png"}}) == std::unexpected(VfsError::InvalidPath));
    CHECK(MakeAliasedMount(bk, {{"b.png", "../a.png"}}) == std::unexpected(VfsError::InvalidPath));
    CHECK(MakeAliasedMount(bk, {{"x.png", "y.png"}, {"y.png", "x.png"}}) == std::unexpected(VfsError::Corrupt));
    CHECK(MakeAliasedMount(bk, {{"b.png", "missing.png"}}) == std::unexpected(VfsError::Corrupt));
    Vfs al;
    al.Add(*MakeAliasedMount(bk, {{"c.png", "b.png"}, {"b.png", "a.png"}}), 10);
    const auto la = al.Add(Mem({{"a.png", ToBytes("LOOSE_A")}}), 50);
    CHECK((ReadAll(al, "a.png") == "LOOSE_A" && ReadAll(al, "b.png") == "A" && ReadAll(al, "c.png") == "A" &&
           al.Remove(la) && ReadAll(al, "a.png") == "A"));
}

TEST_CASE("vfs: synchronous reads retain their selected mount during concurrent replacement") {
    JobSystem jobs{1};
    AsyncVFS mounted{jobs};
    constexpr StrView kSpritePath = "level/actors/sprite.bin";
    const auto id = mounted.AddMount(Mem({{Str{kSpritePath}, ToBytes("old")}}));
    const auto saved = mounted.Snapshot();
    auto latest = std::make_shared<MutableMemoryMount>();
    latest->Set(Str{kSpritePath}, ToBytes("new"));
    std::array<byte, 3> buffer{};
    const auto visited = saved.WithFile(kSpritePath, [&](const ByteSource& pinned) -> Expected<void, VfsError> {
        std::jthread replace([&] {
            mounted.RemoveMount(id);
            mounted.AddMount(latest);
        });
        replace.join();
        if (!ReadExact(pinned, 0u, buffer)) return std::unexpected(VfsError::Io);
        return {};
    });
    REQUIRE(visited);
    CHECK(fixtures::ToText(buffer) == "old");
    CHECK(ReadAll(saved, kSpritePath) == "old");
    const auto current = mounted.Snapshot();
    CHECK((current.ReadRange(kSpritePath, 0u, buffer) == buffer.size() && fixtures::ToText(buffer) == "new"));
    const auto selected = current.SelectFile(kSpritePath);
    REQUIRE(selected);
    latest->Set(Str{kSpritePath}, ToBytes("resized"));
    CHECK(selected->Open() == std::unexpected(VfsError::Io));
    CHECK(ReadAll(current, kSpritePath) == "resized");
}

TEST_CASE("vfs: standard Zstd frames, stream completion and read-only legacy state") {
    // zstd --no-check on stdin omits the content size. A truncated frame must never produce a partial asset.
    constexpr u8 kStreamingFrame[]{0x28, 0xB5, 0x2F, 0xFD, 0x00, 0x58, 0x29, 0x00, 0x00, 'R', 'G', 'B', 'A', '8'};
    const auto frame = std::as_bytes(std::span{kStreamingFrame});
    const auto pixels = ToBytes("RGBA8");
    CHECK(ZstdDecompress(frame, pixels.size()) == pixels);
    CHECK(ZstdDecompress(frame.first(frame.size() - 1u)) == std::unexpected(ZstdError::CorruptFrame));

    std::vector<byte> plain(usize{256} * 1024u);
    for (usize i = 0u; i < plain.size(); ++i) plain[i] = static_cast<byte>(i % 13u);
    const auto encoded = ZstdCompress(plain);
    REQUIRE((encoded && encoded->size() < plain.size() / 10u));
    const auto magic = frame.first(4u);
    REQUIRE(encoded->size() >= magic.size());
    CHECK(std::ranges::equal(std::span{*encoded}.first(magic.size()), magic));
    CHECK(ZstdDecompress(*encoded, plain.size()) == plain);
    CHECK(ZstdDecompress(*encoded, usize{64} * 1024u) == std::unexpected(ZstdError::OutputTooLarge));

    constexpr u8 kLegacyState[]{
        'O',  'B',  'Z',  '1',  5u,   0u,   0u,   0u,   0u,   0u,   0u,   0u,   0x78,
        0x5E, 0x0B, 0x72, 0x77, 0x72, 0xB4, 0x00, 0x00, 0x04, 0x3B, 0x01, 0x55,
    };
    const auto old_state = std::as_bytes(std::span{kLegacyState});
    std::vector<byte> storage;
    CHECK_FALSE(ZstdDecompress(old_state));
    const auto restored = DecodeStatePayload(old_state, storage, pixels.size());
    CHECK((restored && std::ranges::equal(*restored, pixels)));
    CHECK(DecodeStatePayload(old_state, storage, pixels.size() - 1u) == std::unexpected(ZstdError::OutputTooLarge));
    CHECK_FALSE(DecodeStatePayload(old_state.first(old_state.size() - 1u), storage));
    const auto raw = DecodeStatePayload(pixels, storage);
    CHECK((raw && raw->data() == pixels.data()));
}

TEST_CASE("vfs_assets: off-main-thread streaming, AssetSystem hot-reload, and provenance") {
    JobSystem jobs{3};

    // 1. Off-main-thread streaming.
    {
        constexpr u64 kLarge = u64{8} * 1024 * 1024;
        const auto main_tid = std::this_thread::get_id();
        std::atomic<bool> saw_main{false};
        std::atomic<bool> done{false};
        std::atomic<u64> bytes{0u};
        class LargeSrc final : public ByteSource {
        public:
            LargeSrc(u64 sz, std::thread::id mt, std::atomic<bool>& sm) : m_sz(sz), m_mt(mt), m_sm(sm) {}
            u64 size() const noexcept override { return m_sz; }
            std::expected<usize, ReadError> ReadAt(u64 off, MutByteSpan out) const override {
                if (std::this_thread::get_id() == m_mt) m_sm.store(true, std::memory_order_relaxed);
                const usize n = static_cast<usize>(std::min<u64>(out.size(), m_sz - off));
                std::memset(out.data(), static_cast<u8>((off >> 16u) ^ 0x5Au), n);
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
                return p == "big.bin" ? std::expected<EntryInfo, VfsError>{EntryInfo{m_sz, false}}
                                      : std::unexpected(VfsError::NotFound);
            }
            std::expected<std::unique_ptr<ByteSource>, VfsError> Open(std::string_view p) const override {
                return p == "big.bin" ? std::expected<std::unique_ptr<ByteSource>, VfsError>{std::make_unique<LargeSrc>(
                                            m_sz, m_mt, m_sm)}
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
        auto lm = std::make_shared<LargeMount>(kLarge, main_tid, saw_main);
        CHECK(lm->List("").has_value());
        avfs.AddMount(lm, 0);
        avfs.StreamAsync(
            "big.bin", usize{1024} * 1024u,
            [&](u64, ByteSpan ch) {
                if (std::this_thread::get_id() == main_tid) saw_main.store(true, std::memory_order_relaxed);
                bytes.fetch_add(ch.size(), std::memory_order_relaxed);
                return true;
            },
            [&](Expected<u64, VfsError>) { done.store(true, std::memory_order_release); });
        while (!done.load(std::memory_order_acquire)) std::this_thread::yield();
        avfs.WaitAll();
        CHECK((!saw_main.load() && bytes.load() == kLarge));
    }

    // 2. AssetSystem dedup, zstd, hot-reload, InvalidatePath, and Stat-only provenance.
    AsyncVFS avfs{jobs};
    auto mount = std::make_shared<MutableMemoryMount>();
    const auto raw = ToBytes("hello_v1");
    mount->Set("data/g.txt", raw);
    mount->Set("data/g.zst", *ZstdCompress(raw, 3));
    mount->Set("textures/hero.png", ToBytes("hero_v1"));
    mount->Set("data/my_hero.png", ToBytes("other_v1"));
    CHECK(mount->List("").has_value());
    avfs.AddMount(mount, 0, "pack.base");

    AssetSystem store{avfs};
    store.RegisterAdapter("custom_noop"_id,
                          [](ByteSpan) -> Expected<AssetPayload, AssetError> { return AssetPayload{}; });
    const auto h1 = store.Request("g_txt"_id, "data/g.txt", kFormatUtf8);
    const auto h2 = store.Request("g_txt"_id, "data/g.txt", kFormatUtf8);
    const auto hz = store.Request("g_zst"_id, "data/g.zst", kFormatZstd);
    const auto hh = store.Request("hero"_id, "textures/hero.png", kFormatUtf8);
    const auto ho = store.Request("other"_id, "data/my_hero.png", kFormatUtf8);
    REQUIRE((h1 == h2 && store.Wait(h1) && store.Wait(hz) && store.Wait(hh) && store.Wait(ho)));
    CHECK((store.get(h1)->text == "hello_v1" && store.get(hz)->bytes == raw && store.DispatchCount() >= 4u));

    mount->Set("textures/hero.png", ToBytes("hero_v2"));
    CHECK((store.InvalidatePath("hero.png") == 1u && store.Wait(hh) && store.get(hh)->text == "hero_v2" &&
           store.get(ho)->text == "other_v1"));
    store.Invalidate("hero"_id);
    store.InvalidateAll();
    REQUIRE(store.Wait(hh));
    store.Release(h1);
    store.Release(h2);
    store.Release(hz);
    store.Release(hh);
    store.Release(ho);
    CHECK(store.ResidentCount() == 0u);
    CHECK(avfs.ResolveProvenance("textures/hero.png") == Opt<Str>{"pack.base"});
}

class ListExtractor final : public core::cook::IGameAssetExtractor {
public:
    ListExtractor(Str id, Str version, Str fp) : m_id(std::move(id)), m_ver(std::move(version)), m_fp(std::move(fp)) {}
    mutable usize extract_calls = 0u;
    Str m_id, m_ver, m_fp;
    std::vector<core::cook::RawExtractedAsset> items;

    [[nodiscard]] StrView ExtractorId() const noexcept override { return m_id; }
    [[nodiscard]] StrView PipelineVersion() const noexcept override { return m_ver; }
    [[nodiscard]] Expected<Str, Str> ComputeSourceFingerprint() const override { return m_fp; }
    [[nodiscard]] Expected<void, Str> ExtractAssets(const AssetCallback& on_asset,
                                                    const ProgressCallback&) const override {
        ++extract_calls;
        for (const auto& item : items)
            if (auto res = on_asset(item); !res) return res;
        return {};
    }
};

TEST_CASE("StartupAssetCooker: identical pixels keep distinct paths and current texture descriptors") {
    using namespace core::cook;
    ListExtractor ext{"test.ext", "1.0.0", "original"};
    RawExtractedAsset tile{};
    tile.kind = AssetKind::Texture2D;
    tile.width = 4u;
    tile.height = 4u;
    tile.raw_bytes = Seq(64u, 0u);
    tile.virtual_path = "textures/a.rgba8";
    ext.items.push_back(tile);
    tile.virtual_path = "textures/b.rgba8";
    ext.items.push_back(std::move(tile));

    StartupAssetCooker cooker;
    cooker.AddPostProcessor(std::make_unique<PixelFaithfulTexturePostProcessor>());
    REQUIRE(cooker.RunStartupCook(ext));
    CHECK(cooker.BuildReadOnlyMount());

    auto& second = ext.items.back();
    second.width = 8u;
    second.height = 2u;
    auto recooked = cooker.RecookAsset(ext, second.virtual_path, false);
    REQUIRE(recooked);
    CHECK(recooked->virtual_path == second.virtual_path);
    CHECK(recooked->metadata.at("pixel_width") == "8");

    ext.m_fp = "revised";
    ext.items.front().metadata["usage"] = "mask";
    second.virtual_path = "Textures\\B.rgba8";
    auto revised = cooker.RunStartupCook(ext);
    REQUIRE(revised);
    CHECK(revised->cache_hit_count == 1u);
    CHECK(cooker.InspectCatalog().front().metadata.at("usage") == "mask");
}

TEST_CASE("StartupAssetCooker: pipeline, OBCK v2 binary cache, corrupt-blob rejection, and 0-LSB audio") {
    using namespace core::cook;

    ListExtractor ext{"test.ext", "1.0.0", "fp_v1"};
    RawExtractedAsset tex{};
    tex.virtual_path = "textures/tile.rgba8";
    tex.kind = AssetKind::Texture2D;
    tex.mime_or_format = "rgba8";
    tex.width = 4u;
    tex.height = 4u;
    tex.raw_bytes.assign(64u, byte{0x7Fu});
    ext.items.push_back(std::move(tex));

    const std::vector<byte> quiet_pcm{byte{0xE8}, byte{0x03}, byte{0x18}, byte{0xFC}};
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

    auto add_procs = [&](StartupAssetCooker& c, bool premul = false) {
        PixelTextureConfig tcfg{};
        tcfg.premultiply_alpha = premul;
        c.AddPostProcessor(std::make_unique<PixelFaithfulTexturePostProcessor>(tcfg));
        c.AddPostProcessor(std::make_unique<AudioNormalizationPostProcessor>(vanilla_audio_cfg));
        c.AddPostProcessor(std::make_unique<SchemaDataTablePostProcessor>());
    };

    StartupAssetCooker cooker;
    add_procs(cooker);
    auto cold = cooker.RunStartupCook(ext);
    REQUIRE((cold && cold->cooked_count == 3u && !cold->warm_boot_fast_path && ext.extract_calls == 1u));

    // OBCK v2 binary cache round-trip + compactness + corrupt-blob rejection.
    const Str json_blob = cooker.SerializeCacheIndexJson();
    const std::vector<byte> bin_blob = cooker.SerializeCacheIndexBinary();
    CHECK((bin_blob.size() >= 48u && bin_blob.size() < json_blob.size() && bin_blob[0] == byte{'O'} &&
           bin_blob[3] == byte{'K'}));

    StartupAssetCooker restored;
    add_procs(restored);
    REQUIRE(restored.LoadCacheIndexBinary(bin_blob).has_value());
    auto warm = restored.RunStartupCook(ext);
    REQUIRE((warm && warm->warm_boot_fast_path && warm->cache_hit_count == 3u && ext.extract_calls == 1u));

    auto mount = restored.BuildReadOnlyMount();
    REQUIRE(mount);
    Vfs vfs;
    (void)vfs.Add(mount, 0);
    CHECK(ReadAll(vfs, "legacy-cooked/tables/items.json") == R"({"a":1,"z":2})");
    auto audio_src = vfs.Open("legacy-cooked/audio/chime.pcm16");
    REQUIRE(audio_src);
    std::vector<byte> cooked_audio(static_cast<usize>((*audio_src)->size()));
    REQUIRE((*audio_src)->ReadAt(0u, cooked_audio).has_value());
    CHECK(cooked_audio == quiet_pcm);

    // Partial invalidation when single stage config changes.
    cooker.ClearPostProcessors();
    add_procs(cooker, true);
    auto partial = cooker.RunStartupCook(ext);
    REQUIRE(
        (partial && !partial->warm_boot_fast_path && partial->cooked_count == 1u && partial->cache_hit_count == 2u));

    // Corrupt OBCK rejection without clobbering loaded state.
    auto bad_magic = bin_blob;
    bad_magic[0] = byte{'X'};
    auto bad_sig = bin_blob;
    bad_sig.back() ^= byte{0x01u};
    auto bad_ver = bin_blob;
    bad_ver[4u] = byte{99u};
    const Blake3Digest h = Blake3::Hash(ByteSpan{bad_ver.data(), bad_ver.size() - kBlake3DigestSize});
    std::memcpy(bad_ver.data() + bad_ver.size() - kBlake3DigestSize, h.data(), kBlake3DigestSize);
    CHECK_FALSE(restored.LoadCacheIndexBinary(ByteSpan{bin_blob.data(), 10u}).has_value());
    CHECK_FALSE(restored.LoadCacheIndexBinary(bad_magic).has_value());
    CHECK_FALSE(restored.LoadCacheIndexBinary(bad_sig).has_value());
    CHECK_FALSE(restored.LoadCacheIndexBinary(bad_ver).has_value());
    CHECK(restored.InspectCatalog().size() == 3u);
}

TEST_CASE("core::Blake3 matches official test vectors across standard, keyed, derive_key, XOF, and streaming") {
    constexpr StrView kOfficialKey = "whats the Elvish word for friend";
    constexpr StrView kOfficialCtx = "BLAKE3 2019-12-27 16:29:52 test vectors context";
    Blake3Digest key{};
    std::memcpy(key.data(), kOfficialKey.data(), key.size());

    struct VectorCase {
        usize len;
        StrView hash_hex, keyed_hex, derive_hex, xof_block2_hex;
    };
    const std::array<VectorCase, 4u> k_vectors{{
        {0u, "af1349b9f5f9a1a6a0404dea36dcc9499bcb25c9adc112b7cc9a93cae41f3262",
         "92b2b75604ed3c761f9d6f62392c8a9227ad0ea3f09573e783f1498a4ed60d26",
         "2cc39783c223154fea8dfb7c1b1660f2ac2dcbd1c1de8277b0b0dd39b7e50d7d",
         "26f5487789e8f660afe6c99ef9e0c52b92e7393024a80459cf91f476f9ffdbda"},
        {64u, "4eed7141ea4a5cd4b788606bd23f46e212af9cacebacdc7d1f4c6dc7f2511b98",
         "ba8ced36f327700d213f120b1a207a3b8c04330528586f414d09f2f7d9ccb7e6",
         "a5c4a7053fa86b64746d4bb688d06ad1f02a18fce9afd3e818fefaa7126bf73e",
         "2b7fbb5b97592d46ffe3e05a6a9b592e2949c74160e4674301bc3f97e04903f8"},
        {1025u, "d00278ae47eb27b34faecf67b4fe263f82d5412916c1ffd97c8cb7fb814b8444",
         "357dc55de0c7e382c900fd6e320acc04146be01db6a8ce7210b7189bd664ea69",
         "effaa245f065fbf82ac186839a249707c3bddf6d3fdda22d1b95a3c970379bcb",
         "e332b0ef84b409108cda080e6269ed4b3e2c3f7d722aa4cdc98d16deb554e562"},
        {102400u, "bc3e3d41a1146b069abffad3c0d44860cf664390afce4d9661f7902e7943e085",
         "1c35d1a5811083fd7119f5d5d1ba027b4d01c0c6c49fb6ff2cf75393ea5db4a7",
         "4652cff7a3f385a6103b5c260fc1593e13c778dbe608efb092fe7ee69df6e9c6",
         "745f0601156c3596cb75065a9c57f35585a52e1ac70f69131c23d611ce11ee4a"},
    }};

    for (const auto& tc : k_vectors) {
        std::vector<byte> input(tc.len);
        for (usize i = 0u; i < tc.len; ++i) input[i] = static_cast<byte>(i % 251u);
        CHECK(Blake3::Hex(input) == tc.hash_hex);
        CHECK(Blake3::FormatHex(Blake3::KeyedHash(key, input)) == tc.keyed_hex);
        CHECK(Blake3::FormatHex(Blake3::DeriveKeyHash(kOfficialCtx, input)) == tc.derive_hex);
        Blake3 stream{};
        usize pos = 0u;
        constexpr std::array<usize, 3u> kSteps{17u, 64u, 333u};
        usize si = 0u;
        while (pos < input.size()) {
            const usize n = std::min(kSteps[si++ % kSteps.size()], input.size() - pos);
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

TEST_CASE("ChunkedRangeSource: SIEVE eviction, bounded read-ahead, and error propagation") {
    constexpr usize kChunkBytes = 64u * kBytesPerKiB;
    constexpr usize kTailBytes = 13u;
    constexpr u64 kDiscSize = u64{kChunkBytes} * 32u + kTailBytes;
    usize fetches = 0u;
    usize max_fetch = 0u;
    bool fail_next = false;
    bool oversized = false;
    io::ChunkedRangeSource src(
        kDiscSize,
        [&](u64 offset, MutByteSpan out) -> Expected<usize, io::ReadError> {
            if (fail_next) return std::unexpected(io::ReadError::SourceFailed);
            ++fetches;
            max_fetch = std::max(max_fetch, out.size());
            for (usize i = 0u; i < out.size(); ++i) out[i] = static_cast<byte>((offset + i) / kChunkBytes);
            return out.size() + static_cast<usize>(oversized);
        },
        kChunkBytes, 4u, 2u);

    std::array<byte, 32u> buf{};
    // Hot chunk 0 survives sequential scan of 1..4 via SIEVE visited bit.
    REQUIRE((src.ReadAt(0u, buf) == buf.size() && src.ReadAt(0u, buf) == buf.size()));
    for (u64 c = 1u; c <= 4u; ++c) {
        REQUIRE(src.ReadAt(c * kChunkBytes, buf) == buf.size());
        CHECK(buf.front() == static_cast<byte>(c));
    }
    const usize after_scan = fetches;
    REQUIRE(src.ReadAt(0u, buf) == buf.size());
    CHECK((fetches == after_scan && max_fetch == 2u * kChunkBytes && src.ChunkSize() == kChunkBytes &&
           src.Stats().readahead_chunks > 0u));

    CHECK(src.ReadAt(kDiscSize + 1u, buf) == std::unexpected(io::ReadError::OutOfRange));
    fail_next = true;
    CHECK(src.ReadAt(10u * kChunkBytes, buf) == std::unexpected(io::ReadError::SourceFailed));
    fail_next = false;
    oversized = true;
    CHECK(src.ReadAt(10u * kChunkBytes, buf) == std::unexpected(io::ReadError::SourceFailed));
    oversized = false;
    REQUIRE(src.ReadAt(10u * kChunkBytes, buf) == buf.size());
    CHECK(buf.front() == byte{10u});

    // Both cold chunks are already in the requested interval, even without a sequential history.
    const usize before_crossing = fetches;
    REQUIRE(src.ReadAt(19u * kChunkBytes - 1u, buf) == buf.size());
    CHECK((fetches == before_crossing + 1u && buf.front() == byte{18u} && buf.back() == byte{19u}));

    // The final partial chunk can share a fetch with the preceding one.
    for (u64 c = 29u; c <= 30u; ++c) REQUIRE(src.ReadAt(c * kChunkBytes, buf) == buf.size());
    buf.fill(byte{0xFFu});
    REQUIRE(src.ReadAt(kDiscSize - kTailBytes - 1u, buf) == kTailBytes + 1u);
    CHECK((buf[0] == byte{31u} && buf[1] == byte{32u} && buf[kTailBytes] == byte{32u} &&
           buf[kTailBytes + 1u] == byte{0xFFu} && src.Stats().cached_chunks == 4u));
}

TEST_CASE("RemoteRangeDiscSource & RemoteVfsMount: ETag fail-closed, caching, and traversal rejection") {
    u16 reply_status = HttpRangeResponse::kPartialContent;
    Str reply_etag = "\"etag-v1\"";
    bool saw_if_match = false;
    auto disc = RemoteRangeDiscSource::ConnectConditional(
        "http://origin-etag", [&](StrView, const HttpRequestOptions& req) -> Expected<HttpRangeResponse, ReadError> {
            if (!req.range)
                return HttpRangeResponse{
                    200u, ToBytes(R"({"total_bytes":524288,"sector_size":2352,"etag":"\"etag-v1\""})"), "\"etag-v1\""};
            saw_if_match = (req.if_match == "\"etag-v1\"");
            const auto len = static_cast<usize>(req.range->last - req.range->first + 1u);
            if (reply_status == HttpRangeResponse::kPreconditionFailed)
                return HttpRangeResponse{HttpRangeResponse::kPreconditionFailed, {}, reply_etag};
            return HttpRangeResponse{reply_status, std::vector<byte>(len, byte{0x42u}), reply_etag};
        });
    REQUIRE(disc);
    std::array<byte, 16u> buf{};
    const RemoteRangeDiscSource& rdisc = **disc;
    REQUIRE(rdisc.ReadAt(0u, buf) == buf.size());
    const auto rstats = rdisc.Stats();
    const auto pstats = (*disc)->Stats();
    CHECK((saw_if_match && rdisc.ETag().size() <= 64u && rdisc.SHA256().size() <= 64u &&
           rstats.chunk_misses == pstats.chunk_misses));
    reply_status = HttpRangeResponse::kPreconditionFailed;
    CHECK((*disc)->ReadAt(256u * kBytesPerKiB, buf) == std::unexpected(ReadError::SourceFailed));

    // RemoteVfsMount path traversal & malformed index security.
    auto bad_idx = RemoteVfsMount::Connect("http://origin", [](StrView, Opt<HttpByteRange>) {
        return HttpRangeResponse{200u, ToBytes(R"([{"path":"a/../b","size":1,"directory":false}])")};
    });
    CHECK(bad_idx == std::unexpected(VfsError::InvalidPath));

    usize requests = 0u;
    auto mount = RemoteVfsMount::Connect(
        "http://origin", [&](StrView, Opt<HttpByteRange> range) -> Expected<HttpRangeResponse, ReadError> {
            if (!range)
                return HttpRangeResponse{200u, ToBytes(R"({"files":[{"path":"data/ui/title text","size":3}]})")};
            ++requests;
            return HttpRangeResponse{200u, ToBytes("abc")};
        });
    REQUIRE(mount);
    for (const StrView path : {"../secret", "a\\..\\secret", "/root", "C:/file", "%2e%2e/file", "a/%252f"}) {
        CHECK((*mount)->Open(path) == std::unexpected(VfsError::InvalidPath));
        CHECK((*mount)->Stat(path) == std::unexpected(VfsError::InvalidPath));
    }
    auto file = (*mount)->Open("DATA\\ui/./Title Text");
    REQUIRE((file && requests == 0u));
    std::array<byte, 2> fbuf{};
    REQUIRE(((*file)->ReadAt(1u, fbuf) == 2u && fbuf[0] == byte{'b'} && requests == 1u));
}

} // namespace
