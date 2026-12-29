#include <engine/client/audio/audio.hpp>
#include <engine/client/ui/ui.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/memory/arena.hpp>
#include <engine/core/memory/lru_cache.hpp>
#include <engine/core/memory/mod_bag.hpp>
#include <engine/core/memory/slot_map.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/sha256.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/rhi/rhi.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/rewind.hpp>
#include <engine/sim/runtime.hpp>

#if defined(ENGINE_BENCH_HAS_SPU)
  #include <bof3/render/audio/spu_synth.hpp>
#endif
#if defined(ENGINE_BENCH_HAS_CODECS)
  #include <bof3/assets/codecs/mdec.hpp>
#endif
#if defined(ENGINE_BENCH_HAS_SCALING)
  #include <engine/sim/scaling/formulas.hpp>
#endif

#include <cmath>
#include <iostream>
#include <memory>
#include <nanobench.h>
#include <string>
#include <vector>

namespace {

using namespace core;
namespace nb = ankerl::nanobench;

#if defined(ENGINE_BENCH_HAS_CODECS)
std::vector<byte> MakeBenchMdecFrame(u16 width, u16 height) {
    const usize mb_cols = width / 16u;
    const usize mb_rows = height / 16u;
    const usize blocks = mb_cols * mb_rows * 6u;
    std::vector<u16> words{};
    words.reserve(blocks * 6u);
    u32 bit_buf = 0u;
    u32 bit_count = 0u;
    const auto push_bits = [&](u32 val, u32 bits) {
        bit_buf = (bit_buf << bits) | (val & ((1u << bits) - 1u));
        bit_count += bits;
        while (bit_count >= 16u) {
            bit_count -= 16u;
            words.push_back(static_cast<u16>((bit_buf >> bit_count) & 0xFFFFu));
        }
    };
    for (usize b = 0u; b < blocks; ++b) {
        const u32 dc = (b % 6u) >= 2u ? static_cast<u32>((b * 7u) & 0x7Fu) : 16u;
        push_bits(dc, 10u);
        push_bits(0x03u, 2u);
        push_bits(0u, 1u);
        push_bits(0x04u, 4u);
        push_bits(1u, 1u);
        push_bits(0x05u, 4u);
        push_bits(0u, 1u);
        push_bits(0x06u, 5u);
        push_bits(1u, 1u);
        push_bits(0x02u, 2u); // EOB
    }
    if (bit_count > 0u) words.push_back(static_cast<u16>((bit_buf << (16u - bit_count)) & 0xFFFFu));

    std::vector<byte> bs(8u + words.size() * 2u);
    const auto put16 = [&](usize off, u16 v) {
        bs[off] = static_cast<byte>(v & 0xFFu);
        bs[off + 1u] = static_cast<byte>(v >> 8u);
    };
    put16(0u, static_cast<u16>(words.size()));
    put16(2u, 0x3800u);
    put16(4u, 2u);
    put16(6u, 2u);
    for (usize i = 0u; i < words.size(); ++i) put16(8u + i * 2u, words[i]);
    return bs;
}
#endif

} // namespace

void BenchAudioSimd() {
    std::cout << "\n=== 4. Interleaved stereo mixing ===\n";
    constexpr usize kL1Frames = 512;
    constexpr usize kFrames = 16384;
    std::vector<f32> src(kFrames * 2u, 0.25f);
    std::vector<f32> dst(kFrames * 2u, 0.10f);

    std::cout << "\n[audio_simd] mixer = " << client::AudioSimdTargetName() << "\n";

    nb::Bench l1_bench;
    l1_bench.title("512 Stereo Frames Mix-Add (L1 Working Set)").unit("batch").warmup(100).minEpochIterations(2000);

    l1_bench.run("inline stereo mix-add (512 frames)", [&] {
        for (usize i = 0; i < kL1Frames * 2u; i += 2) {
            dst[i] += src[i] * 0.65f;
            dst[i + 1] += src[i + 1] * 0.35f;
        }
        nb::doNotOptimizeAway(dst.data());
    });

    l1_bench.run("client stereo mix-add (512 frames)", [&] {
        client::MixAddStereoSimd(dst.data(), src.data(), kL1Frames, 0.65f, 0.35f);
        nb::doNotOptimizeAway(dst.data());
    });

    nb::Bench bench;
    bench.title("16k Stereo Frames Mix-Add").unit("batch").warmup(50).minEpochIterations(200);

    bench.run("inline stereo mix-add (16k frames)", [&] {
        for (usize i = 0; i < kFrames * 2u; i += 2) {
            dst[i] += src[i] * 0.65f;
            dst[i + 1] += src[i + 1] * 0.35f;
        }
        nb::doNotOptimizeAway(dst.data());
    });

    bench.run("client stereo mix-add (16k frames)", [&] {
        client::MixAddStereoSimd(dst.data(), src.data(), kFrames, 0.65f, 0.35f);
        nb::doNotOptimizeAway(dst.data());
    });
}

void BenchAudioEngineReverb() {
    std::cout << "\n=== 4b. SoundWorld::render_audio_frames (stereo comb reverb + active voices) ===\n";
    constexpr u32 kSampleRate = 48000u;
    constexpr u32 kVoiceCount = 8u;
    constexpr u32 kClipFrames = 4096u;

    core::AudioClip clip{};
    clip.sample_rate = kSampleRate;
    clip.channels = 2u;
    clip.pcm_interleaved.resize(static_cast<usize>(kClipFrames) * 2u);
    for (u32 f = 0; f < kClipFrames; ++f) {
        const f32 t = static_cast<f32>(f);
        clip.pcm_interleaved[static_cast<usize>(f) * 2u] = std::sin(t * 0.05f) * 0.25f;
        clip.pcm_interleaved[static_cast<usize>(f) * 2u + 1u] = std::cos(t * 0.07f) * 0.25f;
    }

    auto make_engine = [&](bool reverb_on) {
        auto eng = std::make_unique<client::SoundWorld>(kSampleRate, 2u, 64u, 1024u);
        eng->SetReverbEnabled(reverb_on);
        for (u32 i = 0; i < kVoiceCount; ++i) {
            const f32 pan_x = static_cast<f32>(i) - 3.5f;
            (void)eng->PlayVoice(&clip, Vec3{pan_x, 0.0f, 1.0f}, 0.5f, true);
        }
        return eng;
    };

    auto dry_eng = make_engine(false);
    auto wet_eng = make_engine(true);
    std::vector<f32> out(512u * 2u, 0.0f);

    for (int i = 0; i < 4; ++i) {
        wet_eng->RenderAudioFrames(out.data(), 512u, 2u);
        dry_eng->RenderAudioFrames(out.data(), 512u, 2u);
    }

    nb::Bench b;
    b.title("SoundWorld 8 Stereo Voices").unit("block").warmup(50).minEpochIterations(500);

    b.run("render_audio_frames 256 (dry)", [&] {
        dry_eng->RenderAudioFrames(out.data(), 256u, 2u);
        nb::doNotOptimizeAway(out.data());
    });
    b.run("render_audio_frames 256 (reverb)", [&] {
        wet_eng->RenderAudioFrames(out.data(), 256u, 2u);
        nb::doNotOptimizeAway(out.data());
    });
    b.run("render_audio_frames 512 (reverb)", [&] {
        wet_eng->RenderAudioFrames(out.data(), 512u, 2u);
        nb::doNotOptimizeAway(out.data());
    });

    std::cout << "SoundWorld xruns: dry=" << dry_eng->XrunCount() << ", reverb=" << wet_eng->XrunCount()
              << ", rendered_frames_reverb=" << wet_eng->RenderedFrames() << "\n";
}

void BenchSpuSynth() {
#if defined(ENGINE_BENCH_HAS_SPU)
    std::cout << "\n=== 4d. Accurate PS1 SPUSynth (24 voices, ADPCM+Gauss+ADSR, HW Reverb, StudioHd, Resample) ===\n";
    using namespace bof3::audio;

    std::vector<byte> adpcm(64u * kAdpcmBlockBytes, byte{0});
    for (usize blk = 0u; blk < 64u; ++blk) {
        const usize off = blk * kAdpcmBlockBytes;
        const u8 filter = static_cast<u8>((blk % 4u) + 1u);
        const u8 shift = static_cast<u8>(2u + (blk % 5u));
        adpcm[off] = static_cast<byte>((filter << 4u) | shift);
        adpcm[off + 1u] = static_cast<byte>(blk == 0u ? 0x04u : (blk == 63u ? 0x03u : 0x00u));
        for (usize j = 2u; j < kAdpcmBlockBytes; ++j) {
            adpcm[off + j] = static_cast<byte>((blk * 29u + j * 17u) & 0xFFu);
        }
    }

    auto make_spu = [&](ReverbQuality quality) {
        auto spu = std::make_unique<SPUSynth>();
        spu->UploadRam(0x1000u, adpcm);
        spu->SetReverbPreset(ReverbPreset::Hall);
        spu->SetReverbQuality(quality);
        spu->SetReverbMasterEnable(true);
        spu->SetMainVolume(0x3FFF, 0x3FFF);
        spu->SetReverbVolume(0x2000, 0x2000);
        spu->SetEonMask(0x00FFFFFFu);
        for (u32 v = 0u; v < kSpuVoiceCount; ++v) {
            VoiceParams vp{};
            vp.start_addr = 0x1000u;
            vp.loop_addr = 0x1000u;
            vp.pitch = static_cast<u16>(0x0A00u + v * 0x00A0u);
            vp.vol_left = static_cast<i16>(0x2400 + (v & 3u) * 0x0300);
            vp.vol_right = static_cast<i16>(0x2400 + ((v + 2u) & 3u) * 0x0300);
            vp.adsr1 = 0x80FFu;
            vp.adsr2 = 0x000Fu;
            spu->KeyOn(v, vp);
        }
        return spu;
    };

    auto spu_hw = make_spu(ReverbQuality::Hardware);
    auto spu_hd = make_spu(ReverbQuality::StudioHd);
    std::vector<i16> pcm_i16(512u * 2u, 0);
    std::vector<f32> pcm_f32(512u * 2u, 0.0f);

    for (u32 i = 0u; i < 8u; ++i) {
        spu_hw->RenderStereoI16(pcm_i16.data(), 512u);
        spu_hd->RenderStereoI16(pcm_i16.data(), 512u);
    }

    nb::Bench b;
    b.title("SPUSynth 24 Voices (512 frames)").unit("block").warmup(30).minEpochIterations(200);

    b.run("SPUSynth 24v HW Reverb RenderStereoI16 (512f)", [&] {
        spu_hw->RenderStereoI16(pcm_i16.data(), 512u);
        nb::doNotOptimizeAway(pcm_i16.data());
    });
    b.run("SPUSynth 24v StudioHd RenderStereoI16 (512f)", [&] {
        spu_hd->RenderStereoI16(pcm_i16.data(), 512u);
        nb::doNotOptimizeAway(pcm_i16.data());
    });
    b.run("SPUSynth 24v HW Reverb RenderStereoF32 (512f)", [&] {
        spu_hw->RenderStereoF32(pcm_f32.data(), 512u);
        nb::doNotOptimizeAway(pcm_f32.data());
    });
    const AudioSynthNode node = spu_hw->AsSynthNode();
    b.run("SPUSynth 24v 44.1->48kHz Resample Callback (512f)", [&] {
        node.render_fn(node.userdata, pcm_f32.data(), 512u, 2u, 48000u);
        nb::doNotOptimizeAway(pcm_f32.data());
    });
#endif
}

void BenchSimRuntimeTick() {
    using namespace core::literals;
    std::cout << "\n=== 4c. SimRuntime::Tick Hot Path (256 SlotMap actors) ===\n";
    constexpr u32 kActors = 256u;
    struct ActorPose {
        Vec3 position{0.0f};
        Vec3 prev_position{0.0f};
    };
    struct ActorTag {};
    core::memory::SlotMap<ActorPose, ActorTag> actors;
    for (u32 i = 0; i < kActors; ++i) {
        const Vec3 pos{static_cast<f32>(i), 1.0f, 2.0f};
        (void)actors.Emplace(ActorPose{pos, pos});
    }

    sim::SimRuntime runtime;
    runtime.Scheduler().RegisterSystem(sim::SimPhase::Sim, "integrate_pos"_id, [&actors](f64 dt) {
        const f32 step = static_cast<f32>(dt);
        for (ActorPose& a : actors.Values()) {
            a.prev_position = a.position;
            a.position.x += step;
        }
    });

    nb::Bench b;
    b.title("SimRuntime::Tick (256 SlotMap Actors)").unit("tick").warmup(100).minEpochIterations(2000);
    b.run("SimRuntime::Tick 256 SlotMap actors", [&] {
        runtime.Tick(1.0 / 60.0);
        nb::doNotOptimizeAway(actors.Size());
    });

    std::cout << "\n=== 4e. Luau Hotpath (System Tick, Wrap Chain, Event Dispatch, HostFn) ===\n";
    sim::SimRuntime luau_world;
    f64 host_sink = 0.0;
    luau_world.Scheduler().RegisterSystem(sim::SimPhase::Sim, "native_step"_id, [&](f64 dt) { host_sink += dt; });

    sim::LuauHost luau{luau_world};
    luau.RegisterHostFunction(
        "bench", "accum",
        [&](StrView, Span<const sim::LuauScalar> args) -> Expected<std::vector<sim::LuauScalar>, Str> {
            if (!args.empty()) {
                if (const auto* n = std::get_if<f64>(args.data())) host_sink += *n;
            }
            return std::vector<sim::LuauScalar>{host_sink};
        });
    (void)luau.EvalModChunk("bench_mod", "control.luau", R"luau(
        local acc = 0
        systems.register("Sim", "luau_step", function(dt)
            acc = acc + dt
            bench.accum(dt)
        end, 10)
        systems.wrap("native_step", function(dt, next_fn)
            next_fn(dt)
        end)
        events.subscribe("bench_ev", function(ev)
            acc = acc + ev.delta
        end)
    )luau");
    (void)luau.EvalModChunk("bench_mod2", "control.luau", R"luau(
        systems.wrap("native_step", function(dt, next_fn)
            next_fn(dt)
        end)
    )luau");

    const std::pair<StrView, sim::LuauScalar> ev_fields[]{{"delta", 1.0}};
    nb::Bench lb;
    lb.title("Luau System/Wrap/Event Hotpath").unit("op").warmup(50).minEpochIterations(1000);
    lb.run("Luau SimRuntime::Tick (sys + 2x wrap + host_fn)", [&] {
        luau_world.Tick(1.0 / 60.0);
        nb::doNotOptimizeAway(host_sink);
    });
    lb.run("Luau DispatchEvent StrID (structured)", [&] {
        luau.DispatchEvent("bench_ev"_id, ev_fields);
        nb::doNotOptimizeAway(host_sink);
    });
}

void BenchRngModBagEventAndHostAbi() {
    using namespace core::literals;
    std::cout << "\n=== 4f. RNGHub, ModBag, EventQueue, and GameHost C-ABI Hotpath ===\n";

    core::RNGHub rng{0x123456789ABCDEF0ULL};
    core::memory::ModBag bag;
    bag.SetInt("mod.alpha", "hp_bonus", 42);
    bag.SetInt("mod.alpha", "ap_bonus", 15);
    bag.SetInt("mod.beta", "speed_pct", 110);

    struct BenchEvent {
        u64 value = 0u;
    };
    sim::SimRuntime host_rt;
    sim::GameHost host{host_rt, nullptr, nullptr, nullptr, &rng};
    const auto& svc = host.Services();
    u64 ev_sum = 0u;
    (void)host_rt.Events().Subscribe<BenchEvent>([&](const BenchEvent& ev) { ev_sum += ev.value; });

    nb::Bench b;
    b.title("Core/Sim Zero-Cost Primitives").unit("op").warmup(100).minEpochIterations(5000);
    b.run("RNGHub::Battle().NextU64()", [&] { nb::doNotOptimizeAway(rng.Battle().NextU64()); });
    b.run("ModBag::Find (hit)", [&] { nb::doNotOptimizeAway(bag.Find("mod.alpha", "hp_bonus")); });
    b.run("EventQueue Enqueue+Flush (1 ev)", [&] {
        host_rt.Events().Enqueue(BenchEvent{1u});
        host_rt.Events().Flush();
        nb::doNotOptimizeAway(ev_sum);
    });
    b.run("GameHost C-ABI CbRngNextU64", [&] { nb::doNotOptimizeAway(svc.rng_next_u64(svc.host, 0u)); });
    b.run("GameHost C-ABI CbFrameIndex", [&] { nb::doNotOptimizeAway(svc.frame_index(svc.host)); });
}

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

void BenchMdecAndScaling() {
    std::cout << "\n=== 9. MDEC 320x240 Frame Decode & Scaling Hot Path ===\n";
#if defined(ENGINE_BENCH_HAS_CODECS)
    constexpr u16 kW = 320u;
    constexpr u16 kH = 240u;
    const auto frame_bs = MakeBenchMdecFrame(kW, kH);
    std::vector<byte> rgba(usize{kW} * usize{kH} * 4u);
    nb::Bench mdec_bench;
    mdec_bench.title("MDEC DecodeFrame 320x240").unit("frame").warmup(10).minEpochIterations(50);
    mdec_bench.run("MDEC DecodeFrame 320x240 RGBA8 (AC+IDCT+YCbCr)", [&] {
        const auto res = bof3::assets::codecs::mdec::DecodeFrame(frame_bs, kW, kH, rgba);
        nb::doNotOptimizeAway(res.has_value());
        nb::doNotOptimizeAway(rgba.data());
    });
#endif
#if defined(ENGINE_BENCH_HAS_SCALING)
    nb::Bench scale_bench;
    scale_bench.title("Scaling DT 0..20 Evaluation").unit("eval").warmup(100).minEpochIterations(2000);
    scale_bench.run("ComputeEncounterSpawnChances + RollDynamicReinforcementCount (DT 0..20)", [&] {
        i64 acc = 0;
        for (i32 dt = 0; dt <= 20; ++dt) {
            const auto chances =
                sim::scaling::ComputeEncounterSpawnChances(0, 0, 0, 20, dt, sim::scaling::kEnemyPackAdaptive);
            acc += chances[3] + sim::scaling::RollDynamicReinforcementCount(dt, dt * 97 + 1, 1);
        }
        nb::doNotOptimizeAway(acc);
    });
#endif
}
