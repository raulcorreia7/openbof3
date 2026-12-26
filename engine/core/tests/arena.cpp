#include <engine/core/memory/arena.hpp>
#include <engine/core/memory/arena_resource.hpp>
#include <engine/core/memory/memory_context.hpp>

#include <array>
#include <cstring>
#include <doctest/doctest.h>
#include <memory_resource>
#include <new>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace core::memory;
using core::kBytesPerMiB;

struct PodRecord {
    u64 id = 0u;
    f32 x = 0.0f;
    f32 y = 0.0f;
};

TEST_CASE("arena: VM reserve, demand commit, zeroed/nozero push, rewind, and decommit reset") {
    Arena arena{usize{16} * kBytesPerMiB, kDefaultVirtualCommitGranularity, "test_vm", MemTag::General};
    CHECK(arena.Reserved() >= usize{16} * kBytesPerMiB);
    CHECK(arena.Committed() == 0u);
    CHECK(arena.Pos() == 0u);
    CHECK(arena.empty());
    CHECK(StrView{arena.DebugName()} == "test_vm");
    CHECK(arena.Tag() == MemTag::General);

    auto* rec = arena.Push<PodRecord>(4u);
    REQUIRE(rec != nullptr);
    for (usize i = 0u; i < 4u; ++i) {
        CHECK(rec[i].id == 0u);
        CHECK(rec[i].x == 0.0f);
    }
    CHECK(arena.Owns(rec));
    CHECK(arena.Committed() >= kDefaultVirtualCommitGranularity);

    const ArenaMark mark = arena.Mark();
    auto span = arena.PushSpan<u32>(32u);
    REQUIRE(span.size() == 32u);
    span[0] = 0xDEADBEEFu;
    CHECK(arena.Pos() > mark);

    const ZStrView dup = arena.DupString("breath_of_fire_3");
    CHECK(dup.View() == "breath_of_fire_3");
    CHECK(dup.CStr()[dup.size()] == '\0');
    CHECK(arena.Owns(dup.data()));

    const usize high_water = arena.HighWater();
    CHECK(high_water >= arena.Pos());

    arena.Rewind(mark);
    CHECK(arena.Pos() == mark);
    CHECK(arena.HighWater() == high_water);

    arena.Reset(true);
    CHECK(arena.Pos() == 0u);
    CHECK(arena.Committed() == 0u);
}

TEST_CASE("arena: fixed stack buffer mode, Make, Clone, ReallocBytes in-place tip, and FreeLast") {
    alignas(64) std::array<byte, 1024> raw{};
    Arena arena{MutByteSpan{raw}};
    CHECK(arena.capacity() == raw.size());
    CHECK(arena.Committed() == raw.size());

    auto* made = arena.Make<PodRecord>(PodRecord{42u, 1.5f, -2.5f});
    REQUIRE(made != nullptr);
    CHECK(made->id == 42u);
    CHECK(made->x == 1.5f);

    const std::array<u32, 4> src{10u, 20u, 30u, 40u};
    const auto cloned = arena.Clone(Span<const u32>{src});
    REQUIRE(cloned.size() == 4u);
    CHECK(cloned[3] == 40u);

    auto* buf = static_cast<u32*>(arena.AllocBytes(4u * sizeof(u32), alignof(u32)));
    REQUIRE(buf != nullptr);
    buf[0] = 1u;
    buf[3] = 4u;

    // Grow in place at tip
    auto* grown = static_cast<u32*>(arena.ReallocBytes(buf, 4u * sizeof(u32), 8u * sizeof(u32), alignof(u32)));
    REQUIRE(grown == buf);
    CHECK(grown[0] == 1u);
    CHECK(grown[3] == 4u);
    CHECK(grown[7] == 0u);

    // Shrink in place at tip
    auto* shrunk = static_cast<u32*>(arena.ReallocBytes(grown, 8u * sizeof(u32), 2u * sizeof(u32), alignof(u32)));
    REQUIRE(shrunk == buf);
    CHECK(arena.FreeLast(shrunk));
    CHECK_FALSE(arena.FreeLast(shrunk));

    // Overflow returns nullptr cleanly
    CHECK(arena.AllocBytes(4096u) == nullptr);
}

TEST_CASE("arena: ArenaTemp / ArenaScope RAII rewind and move semantics") {
    alignas(16) std::array<byte, 512> raw{};
    Arena arena{MutByteSpan{raw}};
    CHECK(arena.Push<u64>(2u) != nullptr);
    const usize base_pos = arena.Pos();

    {
        ArenaTemp tmp{arena};
        CHECK(&tmp.Arena() == &arena);
        CHECK(tmp.Pos() == base_pos);
        CHECK(tmp.Arena().Push<u64>(8u) != nullptr);
        CHECK(arena.Pos() > base_pos);
        ArenaTemp moved = std::move(tmp);
        CHECK(moved.Pos() == base_pos);
    }
    CHECK(arena.Pos() == base_pos);
}

TEST_CASE("arena: Ryan Fleury 2-slot TLS Scratch conflict avoidance and thread isolation") {
    auto s0 = Scratch();
    auto* p0 = s0.Arena().Push<u64>(4u);
    REQUIRE(p0 != nullptr);
    p0[0] = 0x1111ULL;

    const std::array<const Arena*, 1> conflicts{&s0.Arena()};
    {
        auto s1 = Scratch(conflicts);
        CHECK(&s1.Arena() != &s0.Arena());
        auto* p1 = s1.Arena().Push<u64>(4u);
        REQUIRE(p1 != nullptr);
        p1[0] = 0x2222ULL;
        CHECK(p0[0] == 0x1111ULL);
    }

    // Re-acquiring with the same conflict reuses slot 1 at pos 0.
    auto s1_again = Scratch(conflicts);
    CHECK(s1_again.Pos() == 0u);

    // Thread isolation: worker thread has its own independent TLS slots.
    const Arena* main_slot0 = &s0.Arena();
    const Arena* worker_slot0 = nullptr;
    std::thread worker([&]() {
        auto ws = Scratch();
        worker_slot0 = &ws.Arena();
        CHECK(ws.Arena().Push<u32>(16u) != nullptr);
    });
    worker.join();
    CHECK(worker_slot0 != nullptr);
    CHECK(worker_slot0 != main_slot0);
}

TEST_CASE("arena: FrameArena ping-pong and MemoryContext lifecycle") {
    MemoryContextConfig cfg{};
    cfg.frame_reserve_bytes = usize{4} * kBytesPerMiB;
    cfg.scene_reserve_bytes = usize{8} * kBytesPerMiB;
    MemoryContext mem{cfg};

    auto* f0 = mem.FrameAllocTyped<u32>(16u);
    REQUIRE(f0 != nullptr);
    f0[0] = 99u;
    CHECK(mem.Telemetry().frame_used > 0u);

    mem.BeginFrame();
    CHECK(mem.Telemetry().frame_index == 1u);
    CHECK(mem.Telemetry().frame_used == 0u);
    CHECK(mem.Telemetry().previous_frame_used > 0u);
    CHECK(f0[0] == 99u);

    auto* s = mem.SceneAllocTyped<u64>(32u);
    REQUIRE(s != nullptr);
    s[0] = 0xCAFEULL;
    CHECK(mem.Telemetry().scene_used > 0u);

    mem.ResetScene(true);
    CHECK(mem.Telemetry().scene_generation == 1u);
    CHECK(mem.Telemetry().scene_used == 0u);
    CHECK(mem.Telemetry().scene_committed == 0u);
}

TEST_CASE("arena: move construction and move assignment transfer ownership") {
    Arena a{usize{4} * kBytesPerMiB, kDefaultVirtualCommitGranularity, "mover", MemTag::Area};
    auto* p = a.Push<u32>(8u);
    REQUIRE(p != nullptr);
    p[0] = 12345u;
    const usize pos = a.Pos();

    Arena b = std::move(a);
    CHECK(a.capacity() == 0u); // NOLINT(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
    CHECK(b.Pos() == pos);
    CHECK(b.Owns(p));
    CHECK(p[0] == 12345u);
}

TEST_CASE("arena: Trim decommits excess pages while retaining warm working set and AllocString/CopySpan/Format work") {
    Arena a{usize{4} * kBytesPerMiB, kDefaultVirtualCommitGranularity, "trim_test", MemTag::General};

    const ZStrView s = a.AllocString("hello_arena");
    CHECK(s.View() == "hello_arena");
    const std::array<u32, 4> src{10u, 20u, 30u, 40u};
    const auto copied = a.CopySpan(std::span<const u32>{src});
    REQUIRE(copied.size() == 4u);
    CHECK(copied[3] == 40u);
    const ZStrView formatted = a.Format("hp=%d/%d", 42, 100);
    CHECK(formatted.View() == "hp=42/100");

    const usize mark = a.Pos();
    auto* spike = a.Push<u8>(usize{512} * core::kBytesPerKiB);
    REQUIRE(spike != nullptr);
    spike[0] = 0xABu;
    CHECK(a.Committed() >= usize{512} * core::kBytesPerKiB);

    a.PopTo(mark);
    a.Trim(kDefaultVirtualCommitGranularity);
    CHECK(a.Committed() <= usize{128} * core::kBytesPerKiB);
    CHECK(a.Committed() >= kDefaultVirtualCommitGranularity);
    CHECK(s.View() == "hello_arena");
    CHECK(formatted.View() == "hp=42/100");

    auto* again = a.Push<u32>(64u);
    REQUIRE(again != nullptr);
    again[63] = 777u;
    CHECK(again[63] == 777u);
}

TEST_CASE("arena: fixed-bound ArenaResource throws std::bad_alloc on exhaustion with zero silent heap fallback") {
    std::array<byte, 1024> backing{};
    Arena fixed{MutByteSpan{backing}};
    ArenaResource res{fixed};

    std::pmr::vector<u32> vec{&res};
    vec.reserve(32u);
    for (u32 i = 0u; i < 32u; ++i) vec.push_back(i * 3u);
    CHECK(vec.size() == 32u);
    CHECK(vec[31] == 93u);
    CHECK(fixed.Owns(vec.data()));

    std::pmr::string str{"bounded_pmr_string", &res};
    CHECK(str == "bounded_pmr_string");

    CHECK_THROWS_AS((void)res.allocate(4096u, alignof(u64)), std::bad_alloc);
}

TEST_CASE("arena: TLS Scratch auto-trims back to warm 256 KiB working set after spike unwinds") {
    {
        auto s0 = Scratch();
        auto s1 = Scratch(std::array<const Arena*, 1>{&s0.Arena()});
        CHECK(&s0.Arena() != &s1.Arena());

        auto* spike = s0.Arena().Push<u8>(usize{512} * core::kBytesPerKiB);
        REQUIRE(spike != nullptr);
        spike[0] = 1u;
        CHECK(s0.Arena().Committed() >= usize{512} * core::kBytesPerKiB);
    }
    auto check_s0 = Scratch();
    CHECK(check_s0.Arena().Pos() == 0u);
    CHECK(check_s0.Arena().Committed() <= kDefaultScratchRetainBytes);
}

} // namespace
