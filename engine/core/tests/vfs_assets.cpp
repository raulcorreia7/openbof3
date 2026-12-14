#include <engine/core/asset_store.hpp>
#include <engine/core/vfs.hpp>

#include <atomic>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace engine::core;
using namespace engine::core::literals;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

// Synthetic >100 MiB streaming byte_source (zero RAM backing) that records caller thread IDs.
class SyntheticLargeSource final : public foundation::io::byte_source {
public:
    SyntheticLargeSource(u64 total_size, std::thread::id main_tid, std::atomic<bool>& saw_main_thread)
        : total_size_(total_size), main_tid_(main_tid), saw_main_thread_(saw_main_thread) {}

    [[nodiscard]] u64 size() const noexcept override { return total_size_; }

    [[nodiscard]] std::expected<usize, foundation::io::read_error>
    read_at(u64 offset, MutByteSpan out) const override {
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

void test_large_streaming_off_main_thread() {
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

    check(!saw_main_in_source.load(), "byte_source::read_at ran on main thread!");
    check(!saw_main_in_chunk.load(), "stream chunk callback ran on main thread!");
    check(!bad_pattern.load(), "streamed chunk payload mismatch");
    check(chunks_seen.load() == 128u, "expected 128 chunks of 1 MiB");
    check(bytes_seen.load() == kLargeSize, "streamed byte count mismatch");
    check(reported_total.load() == kLargeSize, "reported total bytes mismatch");
    (void)main_ticks;
}

void test_zstd_roundtrip_and_bomb_cap() {
    // Highly compressible payload (1 MiB of repeated pattern)
    std::vector<byte> plain(usize{1024} * 1024);
    for (usize i = 0; i < plain.size(); ++i) {
        plain[i] = static_cast<byte>(i % 13u);
    }

    auto compressed = zstd_compress(ByteSpan{plain}, 3);
    check(compressed.has_value(), "zstd_compress failed");
    check(compressed->size() < plain.size() / 10u, "zstd did not compress repetitive payload");

    auto restored = zstd_decompress(ByteSpan{*compressed}, plain.size());
    check(restored.has_value(), "zstd_decompress failed");
    check(*restored == plain, "zstd roundtrip mismatch");

    // Zip-bomb cap: reject when output exceeds max_output_bytes
    auto rejected = zstd_decompress(ByteSpan{*compressed}, usize{64} * 1024);
    check(!rejected.has_value() && rejected.error() == ZstdError::OutputTooLarge,
          "zstd_decompress did not reject payload exceeding max_output_bytes");
}

void test_asset_store_lifecycle_and_hot_reload() {
    JobSystem jobs{3};
    AsyncVfs vfs{jobs};
    auto mount = std::make_shared<MutableMemoryMount>();

    const std::vector<byte> raw_text = to_bytes("hello_open_asset_v1");
    auto zstd_blob = zstd_compress(ByteSpan{raw_text}, 3);
    check(zstd_blob.has_value(), "test zstd_compress failed");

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
    check(h1 == h2, "concurrent requests for same asset_id did not deduplicate");
    check(store.dispatch_count() == 1u, "deduplicated requests dispatched more than once");

    check(store.wait(h1), "AssetStore wait(h1) failed");
    auto p1 = store.get(h1);
    check(p1 != nullptr && p1->text == "hello_open_asset_v1", "UTF-8 asset payload mismatch");

    // Cache hit after Ready
    const AssetHandle h3 = store.request(kAssetId, "data/greeting.txt", kFormatUtf8);
    check(h3 == h1 && store.dispatch_count() == 1u, "cache hit re-dispatched load");

    // Built-in zstd adapter
    const AssetHandle hz = store.request("greeting_zstd"_id, "data/greeting.zst", kFormatZstd);
    check(store.wait(hz), "zstd asset wait failed");
    auto pz = store.get(hz);
    check(pz != nullptr && pz->bytes == raw_text, "zstd asset payload mismatch");

    // Custom adapter
    const AssetHandle hu = store.request("greeting_upper"_id, "data/greeting.txt", kFormatUpper);
    check(store.wait(hu), "custom upper asset wait failed");
    auto pu = store.get(hu);
    check(pu != nullptr && pu->text == "HELLO_OPEN_ASSET_V1", "custom adapter payload mismatch");

    // Live hot-reload via invalidate()
    mount->set("data/greeting.txt", to_bytes("hello_open_asset_v2"));
    check(store.invalidate(kAssetId), "invalidate failed for resident asset");
    check(store.wait(h1), "wait after invalidate failed");
    auto p1_reloaded = store.get(h1);
    check(p1_reloaded != nullptr && p1_reloaded->text == "hello_open_asset_v2", "hot-reloaded payload mismatch");

    // Ref-counted release & eviction (h1, h2, h3 hold 3 refs)
    store.release(h1);
    store.release(h2);
    check(store.get(h3) != nullptr, "asset evicted while ref_count > 0");
    store.release(h3);
    check(store.get(h3) == nullptr, "asset still accessible after ref_count reached 0");

    store.release(hz);
    store.release(hu);
    check(store.resident_count() == 0u, "resident_count != 0 after releasing all handles");
}

} // namespace

int main() {
    try {
        test_large_streaming_off_main_thread();
        test_zstd_roundtrip_and_bomb_cap();
        test_asset_store_lifecycle_and_hot_reload();
    } catch (const std::exception& err) {
        std::cerr << err.what() << '\n';
        return 1;
    }
    return 0;
}
