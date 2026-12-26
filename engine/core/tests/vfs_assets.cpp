#include <engine/core/asset_store.hpp>
#include <engine/core/vfs/async_vfs.hpp>

#include <ankerl/unordered_dense.h>
#include <atomic>
#include <cstring>
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace core;
using namespace core::literals;

// Synthetic >100 MiB streaming byte_source (zero RAM backing) that records caller thread IDs.
class SyntheticLargeSource final : public io::ByteSource {
public:
    SyntheticLargeSource(u64 total_size, std::thread::id main_tid, std::atomic<bool>& saw_main_thread)
        : m_total_size(total_size), m_main_tid(main_tid), m_saw_main_thread(saw_main_thread) {}

    [[nodiscard]] u64 size() const noexcept override { return m_total_size; }

    [[nodiscard]] std::expected<usize, io::ReadError> ReadAt(u64 offset, MutByteSpan out) const override {
        if (std::this_thread::get_id() == m_main_tid) {
            m_saw_main_thread.store(true, std::memory_order_relaxed);
        }
        if (offset > m_total_size) {
            return std::unexpected(io::ReadError::OutOfRange);
        }
        const u64 avail = m_total_size - offset;
        const usize n = static_cast<usize>(std::min<u64>(static_cast<u64>(out.size()), avail));
        // Deterministic fast fill pattern (only stamp stride points + boundaries for speed under TSan/ASan)
        const u8 pattern = static_cast<u8>((offset >> 16u) ^ 0x5Au);
        if (n > 0) {
            std::memset(out.data(), pattern, n);
        }
        return n;
    }

private:
    u64 m_total_size;
    std::thread::id m_main_tid;
    std::atomic<bool>& m_saw_main_thread;
};

class SyntheticLargeMount final : public io::Mount {
public:
    SyntheticLargeMount(Str path, u64 size, std::thread::id main_tid, std::atomic<bool>& saw_main_thread)
        : m_path(std::move(path)), m_size(size), m_main_tid(main_tid), m_saw_main_thread(saw_main_thread) {}

    [[nodiscard]] std::expected<io::EntryInfo, io::VfsError> Stat(std::string_view path) const override {
        if (path == m_path) return io::EntryInfo{m_size, false};
        return std::unexpected(io::VfsError::NotFound);
    }

    [[nodiscard]] std::expected<std::unique_ptr<io::ByteSource>, io::VfsError>
    Open(std::string_view path) const override {
        if (path == m_path) {
            return std::make_unique<SyntheticLargeSource>(m_size, m_main_tid, m_saw_main_thread);
        }
        return std::unexpected(io::VfsError::NotFound);
    }

    [[nodiscard]] std::expected<std::vector<io::DirEntry>, io::VfsError> List(std::string_view) const override {
        return std::vector<io::DirEntry>{};
    }

private:
    Str m_path;
    u64 m_size;
    std::thread::id m_main_tid;
    std::atomic<bool>& m_saw_main_thread;
};

// Mutable memory mount for testing AssetSystem::invalidate() hot-reload.
class MutableMemoryMount final : public io::Mount {
public:
    void Set(Str path, std::vector<byte> data) {
        std::scoped_lock lock(m_mtx);
        m_files[std::move(path)] = std::move(data);
    }

    [[nodiscard]] std::expected<io::EntryInfo, io::VfsError> Stat(std::string_view path) const override {
        std::scoped_lock lock(m_mtx);
        const auto it = m_files.find(Str(path));
        if (it == m_files.end()) return std::unexpected(io::VfsError::NotFound);
        return io::EntryInfo{it->second.size(), false};
    }

    [[nodiscard]] std::expected<std::unique_ptr<io::ByteSource>, io::VfsError>
    Open(std::string_view path) const override {
        std::scoped_lock lock(m_mtx);
        const auto it = m_files.find(Str(path));
        if (it == m_files.end()) return std::unexpected(io::VfsError::NotFound);
        return std::make_unique<io::MemorySource>(it->second);
    }

    [[nodiscard]] std::expected<std::vector<io::DirEntry>, io::VfsError> List(std::string_view) const override {
        return std::vector<io::DirEntry>{};
    }

private:
    mutable std::mutex m_mtx;
    std::unordered_map<Str, std::vector<byte>> m_files;
};

std::vector<byte> ToBytes(StrView text) {
    std::vector<byte> out(text.size());
    if (!text.empty()) std::memcpy(out.data(), text.data(), text.size());
    return out;
}

TEST_CASE("vfs_assets: test_large_streaming_off_main_thread") {
    JobSystem jobs{2};
    io::AsyncVFS vfs{jobs};

    constexpr u64 kLargeSize = u64{128} * 1024 * 1024; // 128 MiB (>100 MiB requirement)
    constexpr usize kChunkSize = usize{1024} * 1024;   // 1 MiB chunks
    const std::thread::id main_tid = std::this_thread::get_id();

    std::atomic<bool> saw_main_in_source{false};
    std::atomic<bool> saw_main_in_chunk{false};
    std::atomic<bool> bad_pattern{false};
    std::atomic<u64> chunks_seen{0};
    std::atomic<u64> bytes_seen{0};
    std::atomic<bool> done{false};
    std::atomic<u64> reported_total{0};

    auto mount = std::make_shared<SyntheticLargeMount>("big_stream.bin", kLargeSize, main_tid, saw_main_in_source);
    vfs.AddMount(mount, 0);

    vfs.StreamAsync(
        "big_stream.bin", kChunkSize,
        [&](u64 offset, ByteSpan chunk) -> bool {
            if (std::this_thread::get_id() == main_tid) {
                saw_main_in_chunk.store(true, std::memory_order_relaxed);
            }
            const byte expected = static_cast<byte>((offset >> 16u) ^ 0x5Au);
            if (chunk.empty() || chunk.front() != expected || chunk.back() != expected) {
                bad_pattern.store(true, std::memory_order_relaxed);
            }
            chunks_seen.fetch_add(1, std::memory_order_relaxed);
            bytes_seen.fetch_add(chunk.size(), std::memory_order_relaxed);
            return true;
        },
        [&](Expected<u64, io::VfsError> total) {
            if (total) {
                reported_total.store(*total, std::memory_order_release);
            }
            done.store(true, std::memory_order_release);
        });

    // Main thread ticks uninterrupted with zero I/O waits while worker streams >100 MiB.
    u64 main_ticks = 0;
    while (!done.load(std::memory_order_acquire)) {
        ++main_ticks;
        std::this_thread::yield();
    }

    vfs.WaitAll();

    REQUIRE_MESSAGE(!saw_main_in_source.load(), "byte_source::read_at ran on main thread!");
    REQUIRE_MESSAGE(!saw_main_in_chunk.load(), "stream chunk callback ran on main thread!");
    REQUIRE_MESSAGE(!bad_pattern.load(), "streamed chunk payload mismatch");
    REQUIRE_MESSAGE(chunks_seen.load() == 128u, "expected 128 chunks of 1 MiB");
    REQUIRE_MESSAGE(bytes_seen.load() == kLargeSize, "streamed byte count mismatch");
    REQUIRE_MESSAGE(reported_total.load() == kLargeSize, "reported total bytes mismatch");
    (void)main_ticks;
}

TEST_CASE("vfs_assets: test_zstd_roundtrip_and_bomb_cap") {
    // Highly compressible payload (1 MiB of repeated pattern)
    std::vector<byte> plain(usize{1024} * 1024);
    for (usize i = 0; i < plain.size(); ++i) {
        plain[i] = static_cast<byte>(i % 13u);
    }

    auto compressed = io::ZstdCompress(ByteSpan{plain}, 3);
    REQUIRE_MESSAGE(compressed.has_value(), "io::zstd_compress failed");
    REQUIRE_MESSAGE(compressed->size() < plain.size() / 10u, "zstd did not compress repetitive payload");

    auto restored = io::ZstdDecompress(ByteSpan{*compressed}, plain.size());
    REQUIRE_MESSAGE(restored.has_value(), "io::zstd_decompress failed");
    REQUIRE_MESSAGE(*restored == plain, "zstd roundtrip mismatch");

    // Zip-bomb cap: reject when output exceeds max_output_bytes
    auto rejected = io::ZstdDecompress(ByteSpan{*compressed}, usize{64} * 1024);
    REQUIRE_MESSAGE((!rejected.has_value() && rejected.error() == io::ZstdError::OutputTooLarge),
                    "io::zstd_decompress did not reject payload exceeding max_output_bytes");

    // Fast negative zstd level (-2) round-trips cleanly for rewind snapshots.
    auto fast_compressed = io::ZstdCompress(ByteSpan{plain}, -2);
    REQUIRE_MESSAGE(fast_compressed.has_value(), "io::ZstdCompress(-2) failed");
    auto fast_restored = io::ZstdDecompress(ByteSpan{*fast_compressed}, plain.size());
    REQUIRE_MESSAGE(fast_restored.has_value(), "io::ZstdDecompress failed on -2 frame");
    REQUIRE_MESSAGE(*fast_restored == plain, "zstd -2 roundtrip mismatch");
}

TEST_CASE("vfs_assets: test_asset_store_lifecycle_and_hot_reload") {
    JobSystem jobs{3};
    io::AsyncVFS vfs{jobs};
    auto mount = std::make_shared<MutableMemoryMount>();

    const std::vector<byte> raw_text = ToBytes("hello_open_asset_v1");
    auto zstd_blob = io::ZstdCompress(ByteSpan{raw_text}, 3);
    REQUIRE_MESSAGE(zstd_blob.has_value(), "test io::zstd_compress failed");

    mount->Set("data/greeting.txt", raw_text);
    mount->Set("data/greeting.zst", *zstd_blob);
    vfs.AddMount(mount, 0);

    AssetSystem store{vfs};

    // Custom FormatAdapter
    static constexpr StrID kFormatUpper = "upper"_id;
    store.RegisterAdapter(kFormatUpper, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
        AssetPayload out{};
        out.format = kFormatUpper;
        out.text.resize(raw.size());
        for (usize i = 0; i < raw.size(); ++i) {
            const c8 ch = static_cast<c8>(raw[i]);
            out.text[i] = (ch >= 'a' && ch <= 'z') ? static_cast<c8>(ch - ('a' - 'A')) : ch;
        }
        return out;
    });

    // Deduplicated concurrent requests for the same asset_id
    constexpr StrID kAssetId = "greeting_text"_id;
    const AssetHandle h1 = store.Request(kAssetId, "data/greeting.txt", kFormatUtf8);
    const AssetHandle h2 = store.Request(kAssetId, "data/greeting.txt", kFormatUtf8);
    REQUIRE_MESSAGE(h1 == h2, "concurrent requests for same asset_id did not deduplicate");
    REQUIRE_MESSAGE(store.DispatchCount() == 1u, "deduplicated requests dispatched more than once");

    REQUIRE_MESSAGE(store.Wait(h1), "AssetSystem wait(h1) failed");
    auto p1 = store.get(h1);
    REQUIRE_MESSAGE((p1 != nullptr && p1->text == "hello_open_asset_v1"), "UTF-8 asset payload mismatch");

    // Cache hit after Ready
    const AssetHandle h3 = store.Request(kAssetId, "data/greeting.txt", kFormatUtf8);
    REQUIRE_MESSAGE((h3 == h1 && store.DispatchCount() == 1u), "cache hit re-dispatched load");

    // Built-in zstd adapter
    const AssetHandle hz = store.Request("greeting_zstd"_id, "data/greeting.zst", kFormatZstd);
    REQUIRE_MESSAGE(store.Wait(hz), "zstd asset wait failed");
    auto pz = store.get(hz);
    REQUIRE_MESSAGE((pz != nullptr && pz->bytes == raw_text), "zstd asset payload mismatch");

    // Custom adapter
    const AssetHandle hu = store.Request("greeting_upper"_id, "data/greeting.txt", kFormatUpper);
    REQUIRE_MESSAGE(store.Wait(hu), "custom upper asset wait failed");
    auto pu = store.get(hu);
    REQUIRE_MESSAGE((pu != nullptr && pu->text == "HELLO_OPEN_ASSET_V1"), "custom adapter payload mismatch");

    // Live hot-reload via invalidate()
    mount->Set("data/greeting.txt", ToBytes("hello_open_asset_v2"));
    REQUIRE_MESSAGE(store.Invalidate(kAssetId), "invalidate failed for resident asset");
    REQUIRE_MESSAGE(store.Wait(h1), "wait after invalidate failed");
    auto p1_reloaded = store.get(h1);
    REQUIRE_MESSAGE((p1_reloaded != nullptr && p1_reloaded->text == "hello_open_asset_v2"),
                    "hot-reloaded payload mismatch");

    // Ref-counted release & eviction (h1, h2, h3 hold 3 refs)
    store.Release(h1);
    store.Release(h2);
    REQUIRE_MESSAGE(store.get(h3) != nullptr, "asset evicted while ref_count > 0");
    store.Release(h3);
    REQUIRE_MESSAGE(store.get(h3) == nullptr, "asset still accessible after ref_count reached 0");

    store.Release(hz);
    store.Release(hu);
    REQUIRE_MESSAGE(store.ResidentCount() == 0u, "resident_count != 0 after releasing all handles");
}

class StatOnlyTrackingMount final : public io::Mount {
public:
    void AddFile(Str path, u64 size) { m_files[std::move(path)] = size; }
    void AddDir(Str path) { m_dirs.insert(std::move(path)); }

    std::expected<io::EntryInfo, io::VfsError> Stat(std::string_view path) const override {
        stat_calls.fetch_add(1u, std::memory_order_relaxed);
        const Str key(path);
        if (const auto it = m_files.find(key); it != m_files.end()) {
            return io::EntryInfo{it->second, false};
        }
        if (m_dirs.contains(key)) {
            return io::EntryInfo{0u, true};
        }
        return std::unexpected(io::VfsError::NotFound);
    }

    std::expected<std::unique_ptr<io::ByteSource>, io::VfsError> Open(std::string_view) const override {
        open_calls.fetch_add(1u, std::memory_order_relaxed);
        return std::unexpected(io::VfsError::Io);
    }

    std::expected<std::vector<io::DirEntry>, io::VfsError> List(std::string_view) const override {
        return std::vector<io::DirEntry>{};
    }

    mutable std::atomic<u32> stat_calls{0u};
    mutable std::atomic<u32> open_calls{0u};

private:
    ankerl::unordered_dense::map<Str, u64> m_files;
    ankerl::unordered_dense::set<Str> m_dirs;
};

TEST_CASE("vfs_assets: resolve_provenance_uses_stat_only_never_open") {
    JobSystem jobs{2};
    io::AsyncVFS vfs{jobs};

    auto base = std::make_shared<StatOnlyTrackingMount>();
    base->AddDir("data");
    base->AddFile("data/shared.dat", 1024u);
    base->AddFile("data/base_only.dat", 512u);

    auto mod = std::make_shared<StatOnlyTrackingMount>();
    mod->AddDir("data");
    mod->AddFile("data/shared.dat", 2048u);

    vfs.AddMount(base, 10, "pack.base");
    vfs.AddMount(mod, 50, "pack.mod");

    const auto p_shared = vfs.ResolveProvenance("data/shared.dat");
    REQUIRE(p_shared.has_value());
    CHECK(*p_shared == "pack.mod");

    const auto p_base = vfs.ResolveProvenance("data/base_only.dat");
    REQUIRE(p_base.has_value());
    CHECK(*p_base == "pack.base");

    // Directories must not resolve as file provenance hits
    CHECK_FALSE(vfs.ResolveProvenance("data").has_value());
    CHECK_FALSE(vfs.ResolveProvenance("data/missing.dat").has_value());

    CHECK(base->stat_calls.load(std::memory_order_relaxed) > 0u);
    CHECK(mod->stat_calls.load(std::memory_order_relaxed) > 0u);
    CHECK(base->open_calls.load(std::memory_order_relaxed) == 0u);
    CHECK(mod->open_calls.load(std::memory_order_relaxed) == 0u);
}

TEST_CASE("vfs_assets: async_vfs_aliases_provenance_and_override_isolation") {
    JobSystem jobs{2};
    io::AsyncVFS vfs{jobs};

    auto pack = io::MakeMemoryMount({{"assets/sprites/a.png", ToBytes("CANON")}});
    REQUIRE(pack.has_value());
    auto aliased = io::MakeAliasedMount(
        *pack, {{"assets/sprites/b.png", "assets/sprites/a.png"}, {"assets/sprites/c.png", "assets/sprites/a.png"}});
    REQUIRE(aliased.has_value());
    vfs.AddMount(std::move(*aliased), 10, "pack.remaster");

    CHECK(vfs.ResolveProvenance("Assets\\Sprites\\B.PNG;1") == Opt<Str>{"pack.remaster"});

    // Loose override of canonical path replaces only a.png without touching b.png or c.png.
    auto loose = io::MakeMemoryMount({{"assets/sprites/a.png", ToBytes("MOD_A")}});
    REQUIRE(loose.has_value());
    const auto loose_id = vfs.AddMount(*loose, 50, "mod.loose");

    CHECK(vfs.ResolveProvenance("assets/sprites/a.png") == Opt<Str>{"mod.loose"});
    CHECK(vfs.ResolveProvenance("assets/sprites/b.png") == Opt<Str>{"pack.remaster"});

    // Same-priority conflict produces ambiguity rather than arbitrary provenance.
    auto rival = io::MakeMemoryMount({{"assets/sprites/a.png", ToBytes("RIVAL_A")}});
    REQUIRE(rival.has_value());
    const auto rival_id = vfs.AddMount(*rival, 50, "mod.rival");
    CHECK_FALSE(vfs.ResolveProvenance("assets/sprites/a.png").has_value());
    REQUIRE(vfs.RemoveMount(rival_id));

    auto read_sync = [&](StrView path) -> Str {
        Str out;
        vfs.ReadAsync(path, [&](io::AsyncVFS::ReadResult res) {
            if (res) {
                out.assign(reinterpret_cast<const char*>(res->data()), res->size());
            }
        });
        vfs.WaitAll();
        return out;
    };

    CHECK(read_sync("assets/sprites/a.png") == "MOD_A");
    CHECK(read_sync("assets/sprites/b.png") == "CANON");
    CHECK(read_sync("assets/sprites/c.png") == "CANON");

    REQUIRE(vfs.RemoveMount(loose_id));
    CHECK(vfs.ResolveProvenance("assets/sprites/a.png") == Opt<Str>{"pack.remaster"});
    CHECK(read_sync("assets/sprites/a.png") == "CANON");
}

TEST_CASE("vfs_assets: asset_store_invalidate_path_and_all") {
    JobSystem jobs{2};
    io::AsyncVFS vfs{jobs};
    auto mount = std::make_shared<MutableMemoryMount>();
    mount->Set("textures/hero.png", ToBytes("hero_v1"));
    mount->Set("textures/enemy.png", ToBytes("enemy_v1"));
    mount->Set("data/my_hero.png", ToBytes("other_v1"));
    vfs.AddMount(mount, 0);

    AssetSystem store{vfs};
    const AssetHandle h_hero = store.Request("hero"_id, "textures/hero.png", kFormatUtf8);
    const AssetHandle h_enemy = store.Request("enemy"_id, "textures/enemy.png", kFormatUtf8);
    const AssetHandle h_other = store.Request("other"_id, "data/my_hero.png", kFormatUtf8);
    REQUIRE(store.Wait(h_hero));
    REQUIRE(store.Wait(h_enemy));
    REQUIRE(store.Wait(h_other));
    CHECK(store.InvalidationCount() == 0u);
    CHECK(store.DispatchCount() == 3u);

    mount->Set("textures/hero.png", ToBytes("hero_v2"));
    mount->Set("data/my_hero.png", ToBytes("other_v2"));

    // Path-boundary suffix match reloads textures/hero.png without touching data/my_hero.png or textures/enemy.png.
    CHECK(store.InvalidatePath("hero.png") == 1u);
    CHECK(store.InvalidationCount() == 1u);
    CHECK(store.DispatchCount() == 4u);
    REQUIRE(store.Wait(h_hero));
    CHECK(store.get(h_hero)->text == "hero_v2");
    CHECK(store.get(h_other)->text == "other_v1");

    // Full host watch path ending with the VFS path also matches.
    mount->Set("textures/hero.png", ToBytes("hero_v3"));
    CHECK(store.InvalidatePath("/watch/root/textures/hero.png") == 1u);
    CHECK(store.InvalidationCount() == 2u);
    REQUIRE(store.Wait(h_hero));
    CHECK(store.get(h_hero)->text == "hero_v3");

    // Non-matching path leaves invalidation count unchanged.
    CHECK(store.InvalidatePath("missing/file.png") == 0u);
    CHECK(store.InvalidationCount() == 2u);

    // invalidate_all reloads every resident asset.
    mount->Set("textures/enemy.png", ToBytes("enemy_v2"));
    CHECK(store.InvalidateAll() == 3u);
    CHECK(store.InvalidationCount() == 5u);
    REQUIRE(store.Wait(h_hero));
    REQUIRE(store.Wait(h_enemy));
    REQUIRE(store.Wait(h_other));
    CHECK(store.get(h_enemy)->text == "enemy_v2");
    CHECK(store.get(h_other)->text == "other_v2");

    store.Release(h_hero);
    store.Release(h_enemy);
    store.Release(h_other);
    CHECK(store.ResidentCount() == 0u);
}

} // namespace
