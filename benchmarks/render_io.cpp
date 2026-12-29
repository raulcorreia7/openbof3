#include <engine/client/ui/ui.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/core/memory/lru_cache.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/rewind.hpp>
#include <engine/sim/runtime.hpp>

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic push
  #pragma GCC diagnostic ignored "-Wconversion"
  #pragma GCC diagnostic ignored "-Wsign-conversion"
#endif

#include <nanobench.h>

#if defined(__GNUC__) || defined(__clang__)
  #pragma GCC diagnostic pop
#endif

#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace core;
namespace nb = ankerl::nanobench;

} // namespace

void BenchFrameArenaUiAndBatching() {
    std::cout << "\n=== 5. Per-Frame Arena UI Draw List vs Heap std::vector (1024 quads/frame) ===\n";
    constexpr usize kQuads = 1024u;
    FrameArena frame_arena{usize{4} * 1024 * 1024, usize{64} * 1024};

    nb::Bench b;
    b.title("1024 UI Quads / Frame").unit("frame").warmup(50).minEpochIterations(500);

    b.run("heap std::vector<UIDrawQuad> (new per frame)", [&] {
        std::vector<client::UIDrawQuad> list;
        for (usize i = 0; i < kQuads; ++i) {
            list.push_back( // NOLINT(performance-inefficient-vector-operation)
                client::UIDrawQuad{{static_cast<f32>(i), 0.0f, 32.0f, 16.0f}, {1, 1, 1, 1}, 10u, 0u});
        }
        nb::doNotOptimizeAway(list.data());
    });

    b.run("FrameArena ArenaUIDrawList (0 heap allocs/frame)", [&] {
        frame_arena.swap(false);
        client::ArenaUIDrawList list{frame_arena.Current(), kQuads};
        for (usize i = 0; i < kQuads; ++i) {
            (void)list.PushQuad(client::UIDrawQuad{{static_cast<f32>(i), 0.0f, 32.0f, 16.0f}, {1, 1, 1, 1}, 10u, 0u});
        }
        nb::doNotOptimizeAway(list.Quads().data());
    });
}

void BenchBoundedLruVsUncached() {
    std::cout << "\n=== 6. Bounded O(1) LRU Cache vs Uncached Archive/LZ77 Parse (64 KiB payload) ===\n";
    constexpr usize kPayloadBytes = 64u * 1024u;
    std::vector<byte> raw(kPayloadBytes, byte{0x5A});
    for (usize i = 0; i < kPayloadBytes; ++i) raw[i] = static_cast<byte>((i * 131u) & 0xFFu);

    auto simulate_parse_decompress = [](ByteSpan in) -> std::vector<byte> {
        std::vector<byte> out(in.size());
        u64 acc = 0u;
        for (usize i = 0; i < in.size(); ++i) {
            acc = core::Fnv1a64MixU64(acc, static_cast<u8>(in[i]));
            out[i] = static_cast<byte>(static_cast<u8>(in[i]) ^ static_cast<u8>(acc));
        }
        return out;
    };

    BoundedLRUCache<u32, std::shared_ptr<const std::vector<byte>>> cache{64u, usize{16} * 1024 * 1024};
    for (u32 k = 0; k < 16u; ++k) {
        auto parsed = std::make_shared<const std::vector<byte>>(simulate_parse_decompress(raw));
        (void)cache.Put(k, std::move(parsed), kPayloadBytes);
    }

    nb::Bench b;
    b.title("64 KiB Asset Fetch (16-area working set)").unit("fetch").warmup(50).minEpochIterations(500);

    b.run("uncached parse + decompress (64 KiB)", [&] {
        auto res = simulate_parse_decompress(raw);
        nb::doNotOptimizeAway(res.data());
    });

    u32 idx = 0;
    b.run("BoundedLRUCache O(1) hit (16 MiB cap)", [&] {
        auto* hit = cache.find(idx++ & 15u);
        nb::doNotOptimizeAway(hit);
    });
}

void BenchRhiCoalescedAndDedup() {
    std::cout << "\n=== 7. RHI Coalesced Staging + Content-Hash Texture/VB Deduplication ===\n";
    rhi::Device dev;
    const auto tex = dev.CreateTexture({256u, 256u, 1u, rhi::TextureFormat::RGBA8Unorm, "atlas", false, true});
    const auto vb = dev.CreateBuffer({65536u, 32u, "terrain_vb", rhi::BufferUsage::Vertex});
    std::vector<byte> pixels(256u * 256u * 4u, byte{0x7F});
    std::vector<byte> verts(65536u, byte{0x33});

    // Warm resident content
    dev.BeginUploadBatch();
    (void)dev.UploadTextureRgba8(tex, pixels);
    (void)dev.UploadBuffer(vb, verts);
    (void)dev.EndUploadBatch();
    dev.ResetUploadStats();

    nb::Bench b;
    b.title("Steady-State Frame Upload (256x256 Atlas + 64 KiB Terrain VB)")
        .unit("frame")
        .warmup(50)
        .minEpochIterations(200);

    b.run("coalesced + hash-deduplicated steady frame", [&] {
        dev.BeginUploadBatch();
        const bool ok1 = dev.UploadTextureRgba8(tex, pixels);
        const bool ok2 = dev.UploadBuffer(vb, verts);
        const bool ok3 = dev.EndUploadBatch();
        nb::doNotOptimizeAway(ok1 && ok2 && ok3);
    });

    const auto st = dev.GetUploadStats();
    std::cout << "RHI steady-state upload telemetry: skipped_dedup=" << st.uploads_skipped_dedup
              << ", staging_submits=" << st.staging_submits << ", bytes_uploaded=" << st.bytes_uploaded << "\n";
    dev.DestroyBuffer(vb);
    dev.DestroyTexture(tex);
}

void BenchRewindCompression() {
    std::cout << "\n=== 8. RewindBuffer Zstd-2 State Snapshot Compression (32 KiB state) ===\n";
    std::vector<byte> raw(32u * 1024u, byte{0});
    for (usize i = 0; i < raw.size(); ++i) {
        raw[i] = static_cast<byte>((i * 31u + (i >> 4u)) & 0xFFu);
    }
    sim::RewindBuffer rewind{sim::RewindConfig{.capacity = 64u, .compression_level = -2}};
    u64 tick = 0u;
    nb::Bench b;
    b.title("RewindBuffer Zstd-2 Capture").unit("save").warmup(20).minEpochIterations(200);
    b.run("RewindBuffer::PushBytes (32 KiB state)", [&] {
        const bool ok = rewind.PushBytes(++tick, 1u, raw);
        nb::doNotOptimizeAway(ok);
    });
}

void BenchSha256AndVfs() {
    std::cout << "\n=== 8b. SHA-256 (1 KiB) & Vfs::ReadRange (4 KiB) ===\n";
    std::vector<byte> payload(1024u, byte{0x3C});
    for (usize i = 0; i < payload.size(); ++i) payload[i] = static_cast<byte>((i * 17u) & 0xFFu);

    std::vector<byte> file_bytes(16u * 1024u, byte{0x5A});
    auto mount = io::MakeMemoryMount({io::NamedBytes{"data/table.bin", file_bytes}});
    io::Vfs vfs;
    if (mount) (void)vfs.Add(*mount);
    std::vector<byte> read_buf(4096u);

    nb::Bench b;
    b.title("SHA-256 & VFS ReadRange").unit("op").warmup(100).minEpochIterations(2000);
    b.run("core::Sha256 (1 KiB)", [&] {
        const auto d = core::Sha256(ByteSpan{payload});
        nb::doNotOptimizeAway(d);
    });
    b.run("io::Vfs::ReadRange (4 KiB)", [&] {
        const auto r = vfs.ReadRange("data/table.bin", 1024u, MutByteSpan{read_buf});
        nb::doNotOptimizeAway(r);
    });
}
