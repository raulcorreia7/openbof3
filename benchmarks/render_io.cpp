#include <engine/base/arena.hpp>
#include <engine/base/hash.hpp>
#include <engine/base/jobs.hpp>
#include <engine/base/lru_cache.hpp>
#include <engine/base/strings.hpp>
#include <engine/client/ui.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/snapshot.hpp>
#include <engine/sim/world.hpp>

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

void bench_frame_arena_ui_and_batching() {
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
        client::ArenaUIDrawList list{frame_arena.current(), kQuads};
        for (usize i = 0; i < kQuads; ++i) {
            (void)list.push_quad(client::UIDrawQuad{{static_cast<f32>(i), 0.0f, 32.0f, 16.0f}, {1, 1, 1, 1}, 10u, 0u});
        }
        nb::doNotOptimizeAway(list.quads().data());
    });
}

void bench_bounded_lru_vs_uncached() {
    std::cout << "\n=== 6. Bounded O(1) LRU Cache vs Uncached Archive/LZ77 Parse (64 KiB payload) ===\n";
    constexpr usize kPayloadBytes = 64u * 1024u;
    std::vector<byte> raw(kPayloadBytes, byte{0x5A});
    for (usize i = 0; i < kPayloadBytes; ++i) raw[i] = static_cast<byte>((i * 131u) & 0xFFu);

    auto simulate_parse_decompress = [](ByteSpan in) -> std::vector<byte> {
        std::vector<byte> out(in.size());
        u64 acc = 0u;
        for (usize i = 0; i < in.size(); ++i) {
            acc = core::fnv1a64_mix_u64(acc, static_cast<u8>(in[i]));
            out[i] = static_cast<byte>(static_cast<u8>(in[i]) ^ static_cast<u8>(acc));
        }
        return out;
    };

    BoundedLRUCache<u32, std::shared_ptr<const std::vector<byte>>> cache{64u, usize{16} * 1024 * 1024};
    for (u32 k = 0; k < 16u; ++k) {
        auto parsed = std::make_shared<const std::vector<byte>>(simulate_parse_decompress(raw));
        (void)cache.put(k, std::move(parsed), kPayloadBytes);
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

void bench_rhi_coalesced_and_dedup() {
    std::cout << "\n=== 7. RHI Coalesced Staging + Content-Hash Texture/VB Deduplication ===\n";
    rhi::Device dev;
    const auto tex = dev.create_texture({256u, 256u, 1u, rhi::TextureFormat::RGBA8Unorm, "atlas", false, true});
    const auto vb = dev.create_buffer({65536u, 32u, "terrain_vb", rhi::BufferUsage::Vertex});
    std::vector<byte> pixels(256u * 256u * 4u, byte{0x7F});
    std::vector<byte> verts(65536u, byte{0x33});

    // Warm resident content
    dev.begin_upload_batch();
    (void)dev.upload_texture_rgba8(tex, pixels);
    (void)dev.upload_buffer(vb, verts);
    (void)dev.end_upload_batch();
    dev.reset_upload_stats();

    nb::Bench b;
    b.title("Steady-State Frame Upload (256x256 Atlas + 64 KiB Terrain VB)")
        .unit("frame")
        .warmup(50)
        .minEpochIterations(200);

    b.run("coalesced + hash-deduplicated steady frame", [&] {
        dev.begin_upload_batch();
        const bool ok1 = dev.upload_texture_rgba8(tex, pixels);
        const bool ok2 = dev.upload_buffer(vb, verts);
        const bool ok3 = dev.end_upload_batch();
        nb::doNotOptimizeAway(ok1 && ok2 && ok3);
    });

    const auto st = dev.upload_stats();
    std::cout << "RHI steady-state upload telemetry: skipped_dedup=" << st.uploads_skipped_dedup
              << ", staging_submits=" << st.staging_submits << ", bytes_uploaded=" << st.bytes_uploaded << "\n";
    dev.destroy_buffer(vb);
    dev.destroy_texture(tex);
}

void bench_async_snapshot_compression() {
    std::cout << "\n=== 8. Sync vs Async Zstd Snapshot Compression (256 entities) ===\n";
    sim::SimWorld world;
    auto& reg = world.registry();
    for (u32 i = 0; i < 256u; ++i) {
        const auto e = reg.create();
        reg.emplace<sim::Transform>(e, sim::Transform{Vec3{static_cast<f32>(i), 1.0f, 2.0f}});
        reg.emplace<sim::PrevTransform>(e, sim::PrevTransform{Vec3{static_cast<f32>(i), 1.0f, 2.0f}});
        reg.emplace<sim::Name>(e, sim::Name{StrID{"actor_" + std::to_string(i)}});
    }
    const auto raw = sim::save_world_binary(reg, &world.dynamic_storage(), &world.mod_saves());
    const auto comp = sim::compress_snapshot_bytes(ByteSpan{raw.bytes.data(), raw.bytes.size()}, 3);
    std::cout << "Snapshot size: raw=" << raw.bytes.size() << " B, compressed(SNPZ)=" << comp.bytes.size() << " B ("
              << (100.0 * static_cast<f64>(comp.bytes.size()) / static_cast<f64>(raw.bytes.size())) << "% of raw)\n";

    JobSystem jobs{1u};
    sim::AsyncSnapshotSaver saver{jobs};

    nb::Bench b;
    b.title("Snapshot Compression Main-Thread Cost").unit("save").warmup(20).minEpochIterations(100);

    b.run("sync Zstd compress (deterministic mode)", [&] { saver.submit(raw, nullptr, false, 3); });

    b.run("async Zstd compress submit (non-blocking main thread)", [&] { saver.submit(raw, nullptr, true, 3); });
    saver.wait_all();
}
