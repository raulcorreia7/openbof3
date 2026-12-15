#include <engine/core/arena.hpp>
#include <engine/core/tlsf_pool.hpp>

#include <array>
#include <cstdint>
#include <cstring>
#include <doctest/doctest.h>
#include <limits>
#include <string>

namespace {

using namespace engine::core;

TEST_CASE("arena: test_linear_arena_and_scope") {
    alignas(64) std::array<byte, 4096> storage{};
    LinearArena arena{MutByteSpan{storage}};

    REQUIRE_MESSAGE((arena.used() == 0 && arena.capacity() == 4096 && arena.remaining() == 4096),
                    "initial LinearArena state wrong");

    u32* first = arena.alloc<u32>(4);
    REQUIRE_MESSAGE(first != nullptr, "LinearArena alloc<u32> failed");
    for (u32 i = 0; i < 4; ++i) first[i] = i + 10u;

    const usize after_first = arena.used();
    {
        ArenaScope scope{arena};
        void* aligned64 = arena.alloc_bytes(128, 64);
        REQUIRE_MESSAGE(aligned64 != nullptr, "64-byte aligned alloc failed");
        REQUIRE_MESSAGE((reinterpret_cast<uptr>(aligned64) % 64u) == 0u, "pointer not 64-byte aligned");

        const ZStrView copied = arena.dup_string("scoped_temp");
        REQUIRE_MESSAGE((copied == "scoped_temp" && copied.c_str()[copied.size()] == '\0'), "dup_string failed");
        REQUIRE_MESSAGE(arena.used() > after_first, "arena.used did not advance");
    }

    REQUIRE_MESSAGE(arena.used() == after_first, "ArenaScope did not rewind");
    REQUIRE_MESSAGE(arena.high_water() > after_first, "high_water not preserved after rewind");

    // Non-power-of-two alignment must be rejected.
    REQUIRE_MESSAGE(arena.alloc_bytes(16, 3) == nullptr, "invalid alignment should return nullptr");
    // Over-capacity allocation must return nullptr.
    REQUIRE_MESSAGE(arena.alloc_bytes(8192, 16) == nullptr, "over-capacity alloc should return nullptr");

    arena.reset();
    REQUIRE_MESSAGE(arena.used() == 0, "LinearArena reset failed");
}

TEST_CASE("arena: test_pmr_containers") {
    alignas(64) std::array<byte, 8192> storage{};
    LinearArena arena{MutByteSpan{storage}};
    ArenaMemoryResource mr{arena};

    ArenaVec<u32> vec{&mr};
    for (u32 i = 0; i < 100; ++i) vec.push_back(i * 3u);
    REQUIRE_MESSAGE((vec.size() == 100 && vec[50] == 150u), "ArenaVec contents mismatch");

    ArenaStr str{"arena_backed_utf8_string_longer_than_sso_threshold", &mr};
    REQUIRE_MESSAGE(str == "arena_backed_utf8_string_longer_than_sso_threshold", "ArenaStr contents mismatch");
    REQUIRE_MESSAGE(arena.used() > 0, "pmr containers did not allocate from LinearArena");
}

TEST_CASE("arena: test_virtual_arena_and_asan_poison") {
    VirtualArena arena{VirtualArenaConfig{usize{4} * 1024 * 1024, usize{64} * 1024, "test_vm", MemTag::General}};
    REQUIRE_MESSAGE(arena.reserved() >= usize{4} * 1024 * 1024, "VirtualArena reserve too small");
    REQUIRE_MESSAGE((arena.committed() == 0 && arena.used() == 0), "VirtualArena initial state wrong");

    auto* p1 = arena.alloc<u64>(16);
    REQUIRE_MESSAGE(p1 != nullptr, "VirtualArena first alloc failed");
    REQUIRE_MESSAGE(arena.committed() >= usize{64} * 1024, "VirtualArena did not commit granularity");
    p1[0] = 0xCAFEBABE12345678ULL;
    p1[15] = 0xDEADBEEF00000001ULL;

    const auto mark = arena.mark();
    auto* p2 = arena.alloc<u64>(20000); // > 64 KiB, triggers second commit
    REQUIRE_MESSAGE(p2 != nullptr, "VirtualArena growth alloc failed");
    REQUIRE_MESSAGE(arena.committed() >= usize{128} * 1024, "VirtualArena did not grow committed range");
    p2[19999] = 0x1122334455667788ULL;

    // Pointer p1 must never relocate as arena grows.
    REQUIRE_MESSAGE((p1[0] == 0xCAFEBABE12345678ULL && p1[15] == 0xDEADBEEF00000001ULL), "p1 corrupted on growth");

    arena.rewind(mark);
    REQUIRE_MESSAGE(arena.used() == mark.offset, "VirtualArena rewind failed");

#if defined(ENGINE_CORE_HAS_ASAN)
    REQUIRE_MESSAGE(!asan_address_is_poisoned(p1), "live region before mark must NOT be poisoned");
    REQUIRE_MESSAGE(asan_address_is_poisoned(p2), "rewound region MUST be poisoned under ASan");
#endif

    // Re-allocating after rewind must unpoison the memory for reuse.
    auto* p3 = arena.alloc<u64>(16);
    REQUIRE_MESSAGE(p3 != nullptr, "VirtualArena re-alloc after rewind failed");
#if defined(ENGINE_CORE_HAS_ASAN)
    REQUIRE_MESSAGE(!asan_address_is_poisoned(p3), "re-allocated region must be unpoisoned");
#endif
    p3[0] = 42u;
    REQUIRE_MESSAGE(p3[0] == 42u, "re-allocated memory write/read failed");

    arena.reset(true);
    REQUIRE_MESSAGE(arena.used() == 0, "VirtualArena reset used != 0");
    REQUIRE_MESSAGE(arena.committed() == 0, "VirtualArena reset(true) did not decommit");

    // Alloc after decommit must re-commit cleanly.
    auto* p4 = arena.alloc<u32>(8);
    REQUIRE_MESSAGE((p4 != nullptr && arena.committed() >= usize{64} * 1024),
                    "VirtualArena alloc after decommit failed");
    p4[0] = 777u;
    REQUIRE_MESSAGE(p4[0] == 777u, "VirtualArena post-decommit write/read failed");
}

TEST_CASE("arena: test_scratch_conflict_avoidance") {
    ScratchGuard g1 = acquire_scratch();
    auto* a1 = g1.arena().alloc<u32>(4);
    REQUIRE_MESSAGE(a1 != nullptr, "scratch g1 alloc failed");
    a1[0] = 101u;

    const std::array<const VirtualArena*, 1> conflicts{&g1.arena()};
    {
        ScratchGuard g2 = acquire_scratch(conflicts);
        REQUIRE_MESSAGE(&g2.arena() != &g1.arena(), "ScratchGuard aliased conflicted arena");
        auto* a2 = g2.arena().alloc<u32>(4);
        REQUIRE_MESSAGE(a2 != nullptr, "scratch g2 alloc failed");
        a2[0] = 202u;
        REQUIRE_MESSAGE((a1[0] == 101u && a2[0] == 202u), "scratch arenas clobbered each other");
    }

    REQUIRE_MESSAGE(a1[0] == 101u, "g1 clobbered after g2 destruction");
}

TEST_CASE("arena: test_frame_and_area_arenas") {
    FrameArena frames{usize{2} * 1024 * 1024, usize{64} * 1024};
    VirtualArena* buf_a = &frames.current();
    VirtualArena* buf_b = &frames.previous();
    REQUIRE_MESSAGE(buf_a != buf_b, "FrameArena current and previous must be distinct");

    auto* frame0_data = buf_a->alloc<u32>(8);
    REQUIRE_MESSAGE((frame0_data != nullptr && buf_a->used() > 0), "frame 0 alloc failed");

    frames.swap();
    REQUIRE_MESSAGE(frames.frame_index() == 1, "FrameArena frame_index did not increment");
    REQUIRE_MESSAGE((&frames.current() == buf_b && &frames.previous() == buf_a), "FrameArena did not ping-pong");
    REQUIRE_MESSAGE(frames.current().used() == 0, "newly active frame buffer was not reset");
    REQUIRE_MESSAGE(frames.previous().used() > 0, "previous frame buffer should remain intact for 1 frame");

    frames.swap();
    REQUIRE_MESSAGE((&frames.current() == buf_a && frames.current().used() == 0), "FrameArena second swap failed");

    // Global frame arena smoke check
    auto* gf = current_frame_arena().alloc<u32>(4);
    REQUIRE_MESSAGE(gf != nullptr, "current_frame_arena alloc failed");

    // AreaArena
    AreaArena area{VirtualArenaConfig{usize{2} * 1024 * 1024, usize{64} * 1024, "test_area", MemTag::Area}};
    auto span = area.alloc_span<u32>(32);
    REQUIRE_MESSAGE((span.size() == 32 && area.used() > 0), "AreaArena alloc_span failed");
    area.reset(true);
    REQUIRE_MESSAGE((area.used() == 0 && area.committed() == 0), "AreaArena reset(true) failed");
}

TEST_CASE("arena: test_pool_arena_and_engine_heap") {
    struct Widget {
        u32 id = 0;
        std::string label;
    };

    PoolArena<Widget> pool{16};
    const auto h1 = pool.create(Widget{1u, "first"});
    const auto h2 = pool.create(Widget{2u, "second"});
    REQUIRE_MESSAGE((h1.valid() && h2.valid() && pool.alive_count() == 2), "PoolArena create failed");
    REQUIRE_MESSAGE((pool.get(h1)->label == "first" && pool.get(h2)->label == "second"), "PoolArena get mismatch");

    REQUIRE_MESSAGE(pool.destroy(h1), "PoolArena destroy h1 failed");
    REQUIRE_MESSAGE(!pool.destroy(h1), "PoolArena double destroy must return false");
    REQUIRE_MESSAGE((!pool.alive(h1) && pool.get(h1) == nullptr), "stale handle must resolve to nullptr");
    REQUIRE_MESSAGE(pool.alive_count() == 1, "PoolArena alive_count wrong after destroy");

    // Reuse freed slot; generation must bump so h1 remains stale.
    const auto h3 = pool.create(Widget{3u, "reused"});
    REQUIRE_MESSAGE((h3.index == h1.index && h3.generation != h1.generation),
                    "PoolArena slot reuse did not bump generation");
    REQUIRE_MESSAGE(pool.get(h1) == nullptr, "old handle resolved after slot reuse");
    REQUIRE_MESSAGE((pool.get(h3) != nullptr && pool.get(h3)->id == 3u), "new handle get failed");

    pool.clear();
    REQUIRE_MESSAGE((pool.alive_count() == 0 && !pool.alive(h2) && !pool.alive(h3)), "PoolArena clear failed");

    // Tier-5 engine_alloc / engine_free
    void* mem = engine_alloc(256, 64);
    REQUIRE_MESSAGE(mem != nullptr, "engine_alloc failed");
    REQUIRE_MESSAGE((reinterpret_cast<uptr>(mem) % 64u) == 0u, "engine_alloc alignment wrong");
    std::memset(mem, 0xAB, 256);
    engine_free(mem);
    engine_free(nullptr);
    REQUIRE_MESSAGE(engine_alloc(64, 3) == nullptr, "engine_alloc non-pow2 align should fail");
}

TEST_CASE("arena: tlsf_over_alignment_and_overflow_rejection") {
    TlsfPool pool(usize{256} * 1024u);

    // Over-aligned allocations (64, 256, 4096 bytes) + exact free round-trip
    void* p64 = pool.alloc(128u, 64u);
    void* p256 = pool.alloc(512u, 256u);
    void* p4096 = pool.alloc(4096u, 4096u);
    REQUIRE(p64 != nullptr);
    REQUIRE(p256 != nullptr);
    REQUIRE(p4096 != nullptr);
    CHECK((reinterpret_cast<uptr>(p64) % 64u) == 0u);
    CHECK((reinterpret_cast<uptr>(p256) % 256u) == 0u);
    CHECK((reinterpret_cast<uptr>(p4096) % 4096u) == 0u);
    std::memset(p64, 0x11, 128u);
    std::memset(p256, 0x22, 512u);
    std::memset(p4096, 0x33, 4096u);
    pool.free(p256);
    pool.free(p64);
    pool.free(p4096);
    CHECK(pool.live_blocks() == 0u);
    CHECK(pool.used_bytes() == 0u);

    // Reject >= 1 GiB, SIZE_MAX, and non-power-of-two alignments
    CHECK(pool.alloc(usize{1} << 30, 16u) == nullptr);
    CHECK(pool.alloc(std::numeric_limits<usize>::max(), 16u) == nullptr);
    CHECK(pool.alloc(64u, 3u) == nullptr);
    CHECK(pool.alloc(64u, 0u) == nullptr);
}

} // namespace
