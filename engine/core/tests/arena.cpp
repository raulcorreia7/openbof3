#include <engine/core/arena.hpp>

#include <array>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

using namespace engine::core;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

void test_linear_arena_and_scope() {
    alignas(64) std::array<byte, 4096> storage{};
    LinearArena arena{MutByteSpan{storage}};

    check(arena.used() == 0 && arena.capacity() == 4096 && arena.remaining() == 4096,
          "initial LinearArena state wrong");

    u32* first = arena.alloc<u32>(4);
    check(first != nullptr, "LinearArena alloc<u32> failed");
    for (u32 i = 0; i < 4; ++i) first[i] = i + 10u;

    const usize after_first = arena.used();
    {
        ArenaScope scope{arena};
        void* aligned64 = arena.alloc_bytes(128, 64);
        check(aligned64 != nullptr, "64-byte aligned alloc failed");
        check((reinterpret_cast<uptr>(aligned64) % 64u) == 0u, "pointer not 64-byte aligned");

        const ZStrView copied = arena.dup_string("scoped_temp");
        check(copied == "scoped_temp" && copied.c_str()[copied.size()] == '\0', "dup_string failed");
        check(arena.used() > after_first, "arena.used did not advance");
    }

    check(arena.used() == after_first, "ArenaScope did not rewind");
    check(arena.high_water() > after_first, "high_water not preserved after rewind");

    // Non-power-of-two alignment must be rejected.
    check(arena.alloc_bytes(16, 3) == nullptr, "invalid alignment should return nullptr");
    // Over-capacity allocation must return nullptr.
    check(arena.alloc_bytes(8192, 16) == nullptr, "over-capacity alloc should return nullptr");

    arena.reset();
    check(arena.used() == 0, "LinearArena reset failed");
}

void test_pmr_containers() {
    alignas(64) std::array<byte, 8192> storage{};
    LinearArena arena{MutByteSpan{storage}};
    ArenaMemoryResource mr{arena};

    ArenaVec<u32> vec{&mr};
    for (u32 i = 0; i < 100; ++i) vec.push_back(i * 3u);
    check(vec.size() == 100 && vec[50] == 150u, "ArenaVec contents mismatch");

    ArenaStr str{"arena_backed_utf8_string_longer_than_sso_threshold", &mr};
    check(str == "arena_backed_utf8_string_longer_than_sso_threshold", "ArenaStr contents mismatch");
    check(arena.used() > 0, "pmr containers did not allocate from LinearArena");
}

void test_virtual_arena_and_asan_poison() {
    VirtualArena arena{VirtualArenaConfig{usize{4} * 1024 * 1024, usize{64} * 1024, "test_vm", MemTag::General}};
    check(arena.reserved() >= usize{4} * 1024 * 1024, "VirtualArena reserve too small");
    check(arena.committed() == 0 && arena.used() == 0, "VirtualArena initial state wrong");

    auto* p1 = arena.alloc<u64>(16);
    check(p1 != nullptr, "VirtualArena first alloc failed");
    check(arena.committed() >= usize{64} * 1024, "VirtualArena did not commit granularity");
    p1[0] = 0xCAFEBABE12345678ULL;
    p1[15] = 0xDEADBEEF00000001ULL;

    const auto mark = arena.mark();
    auto* p2 = arena.alloc<u64>(20000); // > 64 KiB, triggers second commit
    check(p2 != nullptr, "VirtualArena growth alloc failed");
    check(arena.committed() >= usize{128} * 1024, "VirtualArena did not grow committed range");
    p2[19999] = 0x1122334455667788ULL;

    // Pointer p1 must never relocate as arena grows.
    check(p1[0] == 0xCAFEBABE12345678ULL && p1[15] == 0xDEADBEEF00000001ULL, "p1 corrupted on growth");

    arena.rewind(mark);
    check(arena.used() == mark.offset, "VirtualArena rewind failed");

#if defined(ENGINE_CORE_HAS_ASAN)
    check(!asan_address_is_poisoned(p1), "live region before mark must NOT be poisoned");
    check(asan_address_is_poisoned(p2), "rewound region MUST be poisoned under ASan");
#endif

    // Re-allocating after rewind must unpoison the memory for reuse.
    auto* p3 = arena.alloc<u64>(16);
    check(p3 != nullptr, "VirtualArena re-alloc after rewind failed");
#if defined(ENGINE_CORE_HAS_ASAN)
    check(!asan_address_is_poisoned(p3), "re-allocated region must be unpoisoned");
#endif
    p3[0] = 42u;
    check(p3[0] == 42u, "re-allocated memory write/read failed");

    arena.reset(true);
    check(arena.used() == 0, "VirtualArena reset used != 0");
    check(arena.committed() == 0, "VirtualArena reset(true) did not decommit");

    // Alloc after decommit must re-commit cleanly.
    auto* p4 = arena.alloc<u32>(8);
    check(p4 != nullptr && arena.committed() >= usize{64} * 1024, "VirtualArena alloc after decommit failed");
    p4[0] = 777u;
    check(p4[0] == 777u, "VirtualArena post-decommit write/read failed");
}

void test_scratch_conflict_avoidance() {
    ScratchGuard g1 = acquire_scratch();
    auto* a1 = g1.arena().alloc<u32>(4);
    check(a1 != nullptr, "scratch g1 alloc failed");
    a1[0] = 101u;

    const std::array<const VirtualArena*, 1> conflicts{&g1.arena()};
    {
        ScratchGuard g2 = acquire_scratch(conflicts);
        check(&g2.arena() != &g1.arena(), "ScratchGuard aliased conflicted arena");
        auto* a2 = g2.arena().alloc<u32>(4);
        check(a2 != nullptr, "scratch g2 alloc failed");
        a2[0] = 202u;
        check(a1[0] == 101u && a2[0] == 202u, "scratch arenas clobbered each other");
    }

    check(a1[0] == 101u, "g1 clobbered after g2 destruction");
}

void test_frame_and_area_arenas() {
    FrameArena frames{usize{2} * 1024 * 1024, usize{64} * 1024};
    VirtualArena* buf_a = &frames.current();
    VirtualArena* buf_b = &frames.previous();
    check(buf_a != buf_b, "FrameArena current and previous must be distinct");

    auto* frame0_data = buf_a->alloc<u32>(8);
    check(frame0_data != nullptr && buf_a->used() > 0, "frame 0 alloc failed");

    frames.swap();
    check(frames.frame_index() == 1, "FrameArena frame_index did not increment");
    check(&frames.current() == buf_b && &frames.previous() == buf_a, "FrameArena did not ping-pong");
    check(frames.current().used() == 0, "newly active frame buffer was not reset");
    check(frames.previous().used() > 0, "previous frame buffer should remain intact for 1 frame");

    frames.swap();
    check(&frames.current() == buf_a && frames.current().used() == 0, "FrameArena second swap failed");

    // Global frame arena smoke check
    auto* gf = current_frame_arena().alloc<u32>(4);
    check(gf != nullptr, "current_frame_arena alloc failed");

    // AreaArena
    AreaArena area{VirtualArenaConfig{usize{2} * 1024 * 1024, usize{64} * 1024, "test_area", MemTag::Area}};
    auto span = area.alloc_span<u32>(32);
    check(span.size() == 32 && area.used() > 0, "AreaArena alloc_span failed");
    area.reset(true);
    check(area.used() == 0 && area.committed() == 0, "AreaArena reset(true) failed");
}

void test_pool_arena_and_engine_heap() {
    struct Widget {
        u32 id = 0;
        std::string label;
    };

    PoolArena<Widget> pool{16};
    const auto h1 = pool.create(Widget{1u, "first"});
    const auto h2 = pool.create(Widget{2u, "second"});
    check(h1.valid() && h2.valid() && pool.alive_count() == 2, "PoolArena create failed");
    check(pool.get(h1)->label == "first" && pool.get(h2)->label == "second", "PoolArena get mismatch");

    check(pool.destroy(h1), "PoolArena destroy h1 failed");
    check(!pool.destroy(h1), "PoolArena double destroy must return false");
    check(!pool.alive(h1) && pool.get(h1) == nullptr, "stale handle must resolve to nullptr");
    check(pool.alive_count() == 1, "PoolArena alive_count wrong after destroy");

    // Reuse freed slot; generation must bump so h1 remains stale.
    const auto h3 = pool.create(Widget{3u, "reused"});
    check(h3.index == h1.index && h3.generation != h1.generation, "PoolArena slot reuse did not bump generation");
    check(pool.get(h1) == nullptr, "old handle resolved after slot reuse");
    check(pool.get(h3) != nullptr && pool.get(h3)->id == 3u, "new handle get failed");

    pool.clear();
    check(pool.alive_count() == 0 && !pool.alive(h2) && !pool.alive(h3), "PoolArena clear failed");

    // Tier-5 engine_alloc / engine_free
    void* mem = engine_alloc(256, 64);
    check(mem != nullptr, "engine_alloc failed");
    check((reinterpret_cast<uptr>(mem) % 64u) == 0u, "engine_alloc alignment wrong");
    std::memset(mem, 0xAB, 256);
    engine_free(mem);
    engine_free(nullptr);
    check(engine_alloc(64, 3) == nullptr, "engine_alloc non-pow2 align should fail");
}

} // namespace

int main() {
    try {
        test_linear_arena_and_scope();
        test_pmr_containers();
        test_virtual_arena_and_asan_poison();
        test_scratch_conflict_avoidance();
        test_frame_and_area_arenas();
        test_pool_arena_and_engine_heap();
    } catch (const std::exception& err) {
        std::cerr << err.what() << '\n';
        return 1;
    }
    return 0;
}
