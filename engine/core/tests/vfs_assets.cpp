#include <engine/core/asset_store.hpp>
#include <engine/core/vfs.hpp>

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

using namespace engine::core;
using namespace engine::core::literals;

// Synthetic >100 MiB streaming byte_source (zero RAM backing) that records caller thread IDs.
class SyntheticLargeSource final : public foundation::io::byte_source {
public:
    SyntheticLargeSource(u64 total_size, std::thread::id main_tid, std::atomic<bool>& saw_main_thread)
        : total_size_(total_size), main_tid_(main_tid), saw_main_thread_(saw_main_thread) {}

    [[nodiscard]] u64 size() const noexcept override { return total_size_; }

    [[nodiscard]] std::expected<usize, foundation::io::read_error> read_at(u64 offset, MutByteSpan out) const override {
        if (std::this_thread::get_id() == main_tid_) {
            saw_main_thread_.store(true, std::memory_order_relaxed);
        }
        if (offset > total_size_) {
            return std::unexpected(foundation::io::read_error::out_of_range);
        }
        const u64 avail = total_size_ - offset;
        const usize n = static_cast<usize>(std::min<u64>(static_cast<u64>(out.size()), avail));
        // Deterministic fast fill pattern (only stamp stride points + boundaries for speed under TSan/ASan)
        const u8 pattern = static_cast<u8>((offset >> 16u) ^ 0x5Au);
        if (n > 0) {
            std::memset(out.data(), pattern, n);
        }
        return n;
    }

private:
    u64 total_size_;
    std::thread::id main_tid_;
    std::atomic<bool>& saw_main_thread_;
};

class SyntheticLargeMount final : public foundation::io::mount {
public:
    SyntheticLargeMount(Str path, u64 size, std::thread::id main_tid, std::atomic<bool>& saw_main_thread)
        : path_(std::move(path)), size_(size), main_tid_(main_tid), saw_main_thread_(saw_main_thread) {}

    [[nodiscard]] std::expected<foundation::io::entry_info, foundation::io::vfs_error>
    stat(std::string_view path) const override {
        if (path == path_) return foundation::io::entry_info{size_, false};
        return std::unexpected(foundation::io::vfs_error::not_found);
    }

    [[nodiscard]] std::expected<std::unique_ptr<foundation::io::byte_source>, foundation::io::vfs_error>
    open(std::string_view path) const override {
        if (path == path_) {
            return std::make_unique<SyntheticLargeSource>(size_, main_tid_, saw_main_thread_);
        }
        return std::unexpected(foundation::io::vfs_error::not_found);
    }

    [[nodiscard]] std::expected<std::vector<foundation::io::dir_entry>, foundation::io::vfs_error>
    list(std::string_view) const override {
        return std::vector<foundation::io::dir_entry>{};
    }

private:
    Str path_;
    u64 size_;
    std::thread::id main_tid_;
    std::atomic<bool>& saw_main_thread_;
};

// Mutable memory mount for testing AssetStore::invalidate() hot-reload.
class MutableMemoryMount final : public foundation::io::mount {
public:
    void set(Str path, std::vector<byte> data) {
        std::scoped_lock lock(mtx_);
        files_[std::move(path)] = std::move(data);
    }

    [[nodiscard]] std::expected<foundation::io::entry_info, foundation::io::vfs_error>
    stat(std::string_view path) const override {
        std::scoped_lock lock(mtx_);
        const auto it = files_.find(Str(path));
        if (it == files_.end()) return std::unexpected(foundation::io::vfs_error::not_found);
        return foundation::io::entry_info{it->second.size(), false};
    }

    [[nodiscard]] std::expected<std::unique_ptr<foundation::io::byte_source>, foundation::io::vfs_error>
    open(std::string_view path) const override {
        std::scoped_lock lock(mtx_);
        const auto it = files_.find(Str(path));
        if (it == files_.end()) return std::unexpected(foundation::io::vfs_error::not_found);
        return std::make_unique<foundation::io::memory_source>(it->second);
    }

    [[nodiscard]] std::expected<std::vector<foundation::io::dir_entry>, foundation::io::vfs_error>
    list(std::string_view) const override {
        return std::vector<foundation::io::dir_entry>{};
    }

private:
    mutable std::mutex mtx_;
    std::unordered_map<Str, std::vector<byte>> files_;
};

std::vector<byte> to_bytes(StrView text) {
    std::vector<byte> out(text.size());
    if (!text.empty()) std::memcpy(out.data(), text.data(), text.size());
    return out;
}

TEST_CASE("vfs_assets: test_large_streaming_off_main_thread") {
    JobSystem jobs{2};
    AsyncVfs vfs{jobs};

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
    vfs.add_mount(mount, 0);

    vfs.stream_async(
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
        [&](Expected<u64, foundation::io::vfs_error> total) {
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

    vfs.wait_all();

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

    auto compressed = zstd_compress(ByteSpan{plain}, 3);
    REQUIRE_MESSAGE(compressed.has_value(), "zstd_compress failed");
    REQUIRE_MESSAGE(compressed->size() < plain.size() / 10u, "zstd did not compress repetitive payload");

    auto restored = zstd_decompress(ByteSpan{*compressed}, plain.size());
    REQUIRE_MESSAGE(restored.has_value(), "zstd_decompress failed");
    REQUIRE_MESSAGE(*restored == plain, "zstd roundtrip mismatch");

    // Zip-bomb cap: reject when output exceeds max_output_bytes
    auto rejected = zstd_decompress(ByteSpan{*compressed}, usize{64} * 1024);
    REQUIRE_MESSAGE((!rejected.has_value() && rejected.error() == ZstdError::OutputTooLarge),
                    "zstd_decompress did not reject payload exceeding max_output_bytes");
}

TEST_CASE("vfs_assets: test_asset_store_lifecycle_and_hot_reload") {
    JobSystem jobs{3};
    AsyncVfs vfs{jobs};
    auto mount = std::make_shared<MutableMemoryMount>();

    const std::vector<byte> raw_text = to_bytes("hello_open_asset_v1");
    auto zstd_blob = zstd_compress(ByteSpan{raw_text}, 3);
    REQUIRE_MESSAGE(zstd_blob.has_value(), "test zstd_compress failed");

    mount->set("data/greeting.txt", raw_text);
    mount->set("data/greeting.zst", *zstd_blob);
    vfs.add_mount(mount, 0);

    AssetStore store{vfs};

    // Custom FormatAdapter
    static constexpr StrId kFormatUpper = "upper"_id;
    store.register_adapter(kFormatUpper, [](ByteSpan raw) -> Expected<AssetPayload, AssetError> {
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
    constexpr StrId kAssetId = "greeting_text"_id;
    const AssetHandle h1 = store.request(kAssetId, "data/greeting.txt", kFormatUtf8);
    const AssetHandle h2 = store.request(kAssetId, "data/greeting.txt", kFormatUtf8);
    REQUIRE_MESSAGE(h1 == h2, "concurrent requests for same asset_id did not deduplicate");
    REQUIRE_MESSAGE(store.dispatch_count() == 1u, "deduplicated requests dispatched more than once");

    REQUIRE_MESSAGE(store.wait(h1), "AssetStore wait(h1) failed");
    auto p1 = store.get(h1);
    REQUIRE_MESSAGE((p1 != nullptr && p1->text == "hello_open_asset_v1"), "UTF-8 asset payload mismatch");

    // Cache hit after Ready
    const AssetHandle h3 = store.request(kAssetId, "data/greeting.txt", kFormatUtf8);
    REQUIRE_MESSAGE((h3 == h1 && store.dispatch_count() == 1u), "cache hit re-dispatched load");

    // Built-in zstd adapter
    const AssetHandle hz = store.request("greeting_zstd"_id, "data/greeting.zst", kFormatZstd);
    REQUIRE_MESSAGE(store.wait(hz), "zstd asset wait failed");
    auto pz = store.get(hz);
    REQUIRE_MESSAGE((pz != nullptr && pz->bytes == raw_text), "zstd asset payload mismatch");

    // Custom adapter
    const AssetHandle hu = store.request("greeting_upper"_id, "data/greeting.txt", kFormatUpper);
    REQUIRE_MESSAGE(store.wait(hu), "custom upper asset wait failed");
    auto pu = store.get(hu);
    REQUIRE_MESSAGE((pu != nullptr && pu->text == "HELLO_OPEN_ASSET_V1"), "custom adapter payload mismatch");

    // Live hot-reload via invalidate()
    mount->set("data/greeting.txt", to_bytes("hello_open_asset_v2"));
    REQUIRE_MESSAGE(store.invalidate(kAssetId), "invalidate failed for resident asset");
    REQUIRE_MESSAGE(store.wait(h1), "wait after invalidate failed");
    auto p1_reloaded = store.get(h1);
    REQUIRE_MESSAGE((p1_reloaded != nullptr && p1_reloaded->text == "hello_open_asset_v2"),
                    "hot-reloaded payload mismatch");

    // Ref-counted release & eviction (h1, h2, h3 hold 3 refs)
    store.release(h1);
    store.release(h2);
    REQUIRE_MESSAGE(store.get(h3) != nullptr, "asset evicted while ref_count > 0");
    store.release(h3);
    REQUIRE_MESSAGE(store.get(h3) == nullptr, "asset still accessible after ref_count reached 0");

    store.release(hz);
    store.release(hu);
    REQUIRE_MESSAGE(store.resident_count() == 0u, "resident_count != 0 after releasing all handles");
}

class StatOnlyTrackingMount final : public foundation::io::mount {
public:
    void add_file(Str path, u64 size) { files_[std::move(path)] = size; }
    void add_dir(Str path) { dirs_.insert(std::move(path)); }

    std::expected<foundation::io::entry_info, foundation::io::vfs_error> stat(std::string_view path) const override {
        stat_calls.fetch_add(1u, std::memory_order_relaxed);
        const Str key(path);
        if (const auto it = files_.find(key); it != files_.end()) {
            return foundation::io::entry_info{it->second, false};
        }
        if (dirs_.contains(key)) {
            return foundation::io::entry_info{0u, true};
        }
        return std::unexpected(foundation::io::vfs_error::not_found);
    }

    std::expected<std::unique_ptr<foundation::io::byte_source>, foundation::io::vfs_error>
    open(std::string_view) const override {
        open_calls.fetch_add(1u, std::memory_order_relaxed);
        return std::unexpected(foundation::io::vfs_error::io);
    }

    std::expected<std::vector<foundation::io::dir_entry>, foundation::io::vfs_error>
    list(std::string_view) const override {
        return std::vector<foundation::io::dir_entry>{};
    }

    mutable std::atomic<u32> stat_calls{0u};
    mutable std::atomic<u32> open_calls{0u};

private:
    ankerl::unordered_dense::map<Str, u64> files_;
    ankerl::unordered_dense::set<Str> dirs_;
};

TEST_CASE("vfs_assets: resolve_provenance_uses_stat_only_never_open") {
    JobSystem jobs{2};
    AsyncVfs vfs{jobs};

    auto base = std::make_shared<StatOnlyTrackingMount>();
    base->add_dir("data");
    base->add_file("data/shared.dat", 1024u);
    base->add_file("data/base_only.dat", 512u);

    auto mod = std::make_shared<StatOnlyTrackingMount>();
    mod->add_dir("data");
    mod->add_file("data/shared.dat", 2048u);

    vfs.add_mount(base, 10, "pack.base");
    vfs.add_mount(mod, 50, "pack.mod");

    const auto p_shared = vfs.resolve_provenance("data/shared.dat");
    REQUIRE(p_shared.has_value());
    CHECK(*p_shared == "pack.mod");

    const auto p_base = vfs.resolve_provenance("data/base_only.dat");
    REQUIRE(p_base.has_value());
    CHECK(*p_base == "pack.base");

    // Directories must not resolve as file provenance hits
    CHECK_FALSE(vfs.resolve_provenance("data").has_value());
    CHECK_FALSE(vfs.resolve_provenance("data/missing.dat").has_value());

    CHECK(base->stat_calls.load(std::memory_order_relaxed) > 0u);
    CHECK(mod->stat_calls.load(std::memory_order_relaxed) > 0u);
    CHECK(base->open_calls.load(std::memory_order_relaxed) == 0u);
    CHECK(mod->open_calls.load(std::memory_order_relaxed) == 0u);
}

TEST_CASE("vfs_assets: async_vfs_aliases_provenance_and_override_isolation") {
    JobSystem jobs{2};
    AsyncVfs vfs{jobs};

    auto pack = foundation::io::make_memory_mount({{"assets/sprites/a.png", to_bytes("CANON")}});
    REQUIRE(pack.has_value());
    auto aliased = foundation::io::make_aliased_mount(
        *pack, {{"assets/sprites/b.png", "assets/sprites/a.png"}, {"assets/sprites/c.png", "assets/sprites/a.png"}});
    REQUIRE(aliased.has_value());
    vfs.add_mount(std::move(*aliased), 10, "pack.remaster");

    CHECK(vfs.resolve_provenance("Assets\\Sprites\\B.PNG;1") == Opt<Str>{"pack.remaster"});

    // Loose override of canonical path replaces only a.png without touching b.png or c.png.
    auto loose = foundation::io::make_memory_mount({{"assets/sprites/a.png", to_bytes("MOD_A")}});
    REQUIRE(loose.has_value());
    const auto loose_id = vfs.add_mount(*loose, 50, "mod.loose");

    CHECK(vfs.resolve_provenance("assets/sprites/a.png") == Opt<Str>{"mod.loose"});
    CHECK(vfs.resolve_provenance("assets/sprites/b.png") == Opt<Str>{"pack.remaster"});

    // Same-priority conflict produces ambiguity rather than arbitrary provenance.
    auto rival = foundation::io::make_memory_mount({{"assets/sprites/a.png", to_bytes("RIVAL_A")}});
    REQUIRE(rival.has_value());
    const auto rival_id = vfs.add_mount(*rival, 50, "mod.rival");
    CHECK_FALSE(vfs.resolve_provenance("assets/sprites/a.png").has_value());
    REQUIRE(vfs.remove_mount(rival_id));

    auto read_sync = [&](StrView path) -> Str {
        Str out;
        vfs.read_async(path, [&](AsyncVfs::ReadResult res) {
            if (res) {
                out.assign(reinterpret_cast<const char*>(res->data()), res->size());
            }
        });
        vfs.wait_all();
        return out;
    };

    CHECK(read_sync("assets/sprites/a.png") == "MOD_A");
    CHECK(read_sync("assets/sprites/b.png") == "CANON");
    CHECK(read_sync("assets/sprites/c.png") == "CANON");

    REQUIRE(vfs.remove_mount(loose_id));
    CHECK(vfs.resolve_provenance("assets/sprites/a.png") == Opt<Str>{"pack.remaster"});
    CHECK(read_sync("assets/sprites/a.png") == "CANON");
}

TEST_CASE("vfs_assets: asset_store_invalidate_path_and_all") {
    JobSystem jobs{2};
    AsyncVfs vfs{jobs};
    auto mount = std::make_shared<MutableMemoryMount>();
    mount->set("textures/hero.png", to_bytes("hero_v1"));
    mount->set("textures/enemy.png", to_bytes("enemy_v1"));
    mount->set("data/my_hero.png", to_bytes("other_v1"));
    vfs.add_mount(mount, 0);

    AssetStore store{vfs};
    const AssetHandle h_hero = store.request("hero"_id, "textures/hero.png", kFormatUtf8);
    const AssetHandle h_enemy = store.request("enemy"_id, "textures/enemy.png", kFormatUtf8);
    const AssetHandle h_other = store.request("other"_id, "data/my_hero.png", kFormatUtf8);
    REQUIRE(store.wait(h_hero));
    REQUIRE(store.wait(h_enemy));
    REQUIRE(store.wait(h_other));
    CHECK(store.invalidation_count() == 0u);
    CHECK(store.dispatch_count() == 3u);

    mount->set("textures/hero.png", to_bytes("hero_v2"));
    mount->set("data/my_hero.png", to_bytes("other_v2"));

    // Path-boundary suffix match reloads textures/hero.png without touching data/my_hero.png or textures/enemy.png.
    CHECK(store.invalidate_path("hero.png") == 1u);
    CHECK(store.invalidation_count() == 1u);
    CHECK(store.dispatch_count() == 4u);
    REQUIRE(store.wait(h_hero));
    CHECK(store.get(h_hero)->text == "hero_v2");
    CHECK(store.get(h_other)->text == "other_v1");

    // Full host watch path ending with the VFS path also matches.
    mount->set("textures/hero.png", to_bytes("hero_v3"));
    CHECK(store.invalidate_path("/watch/root/textures/hero.png") == 1u);
    CHECK(store.invalidation_count() == 2u);
    REQUIRE(store.wait(h_hero));
    CHECK(store.get(h_hero)->text == "hero_v3");

    // Non-matching path leaves invalidation count unchanged.
    CHECK(store.invalidate_path("missing/file.png") == 0u);
    CHECK(store.invalidation_count() == 2u);

    // invalidate_all reloads every resident asset.
    mount->set("textures/enemy.png", to_bytes("enemy_v2"));
    CHECK(store.invalidate_all() == 3u);
    CHECK(store.invalidation_count() == 5u);
    REQUIRE(store.wait(h_hero));
    REQUIRE(store.wait(h_enemy));
    REQUIRE(store.wait(h_other));
    CHECK(store.get(h_enemy)->text == "enemy_v2");
    CHECK(store.get(h_other)->text == "other_v2");

    store.release(h_hero);
    store.release(h_enemy);
    store.release(h_other);
    CHECK(store.resident_count() == 0u);
}

} // namespace
