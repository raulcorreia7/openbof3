#include <engine/core/arena.hpp>
#include <engine/core/slot_pool.hpp>
#include <engine/core/tlsf_pool.hpp>

#include <array>
#include <cstdint>
#include <cstring>
#include <doctest/doctest.h>
#include <limits>
#include <memory_resource>
#include <optional>
#include <string>

namespace {

using namespace engine::core;

class CountingResource final : public std::pmr::memory_resource {
public:
    usize allocate_calls = 0;
    usize deallocate_calls = 0;
    usize last_allocate_bytes = 0;
    usize last_allocate_alignment = 0;
    void* last_allocated_ptr = nullptr;
    usize last_deallocate_bytes = 0;
    usize last_deallocate_alignment = 0;
    bool returned_allocation{};

protected:
    void* do_allocate(usize bytes, usize alignment) override {
        ++allocate_calls;
        last_allocate_bytes = bytes;
        last_allocate_alignment = alignment;
        void* ptr = storage_.data();
        usize space = storage_.size();
        if (last_allocated_ptr || !std::align(alignment, bytes, ptr, space)) throw std::bad_alloc{};
        last_allocated_ptr = ptr;
        return last_allocated_ptr;
    }

    void do_deallocate(void* ptr, usize bytes, usize alignment) override {
        ++deallocate_calls;
        last_deallocate_bytes = bytes;
        last_deallocate_alignment = alignment;
        returned_allocation = ptr == last_allocated_ptr;
        last_allocated_ptr = nullptr;
    }

    [[nodiscard]] bool do_is_equal(const std::pmr::memory_resource& other) const noexcept override {
        return this == &other;
    }

private:
    std::array<byte, 8192> storage_{};
};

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

    FrameArena other{usize{1024} * 1024, usize{64} * 1024};
    REQUIRE(other.current().alloc<u32>(4) != nullptr);
    CHECK(frames.current().used() == 0);
    CHECK(other.frame_index() == 0);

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
    void* odd = engine_alloc(3, 4096);
    REQUIRE(odd != nullptr);
    CHECK(reinterpret_cast<uptr>(odd) % 4096 == 0);
    engine_free(odd);
    void* mem = engine_alloc(256, 64);
    REQUIRE_MESSAGE(mem != nullptr, "engine_alloc failed");
    REQUIRE_MESSAGE((reinterpret_cast<uptr>(mem) % 64u) == 0u, "engine_alloc alignment wrong");
    std::memset(mem, 0xAB, 256);
    engine_free(mem);
    engine_free(nullptr);
    REQUIRE_MESSAGE(engine_alloc(64, 3) == nullptr, "engine_alloc non-pow2 align should fail");
}

TEST_CASE("arena: pmr_overflow_forwards_original_size_and_alignment") {
    alignas(64) std::array<byte, 64> storage{};
    LinearArena arena{MutByteSpan{storage}};
    CountingResource upstream;
    ArenaMemoryResource resource{arena, &upstream};

    constexpr usize kOverflowBytes = 4096;
    constexpr usize kOverflowAlign = 64;
    void* overflow = resource.allocate(kOverflowBytes, kOverflowAlign);
    REQUIRE(overflow != nullptr);
    REQUIRE((reinterpret_cast<uptr>(overflow) % kOverflowAlign) == 0u);
    REQUIRE(arena.used() == 0u);
    REQUIRE(upstream.allocate_calls == 1u);
    REQUIRE(upstream.last_allocate_bytes == kOverflowBytes);
    REQUIRE(upstream.last_allocate_alignment == kOverflowAlign);
    REQUIRE(upstream.last_allocated_ptr == overflow);

    std::memset(overflow, 0x5A, kOverflowBytes);
    resource.deallocate(overflow, kOverflowBytes, kOverflowAlign);
    REQUIRE(upstream.deallocate_calls == 1u);
    REQUIRE(upstream.returned_allocation);
    REQUIRE(upstream.last_deallocate_bytes == kOverflowBytes);
    REQUIRE(upstream.last_deallocate_alignment == kOverflowAlign);

    void* arena_owned = resource.allocate(32, 16);
    REQUIRE(arena_owned != nullptr);
    REQUIRE(arena.used() > 0u);
    REQUIRE(arena.owns(static_cast<const void*>(arena_owned)));
    REQUIRE(upstream.allocate_calls == 1u);

    resource.deallocate(arena_owned, 32, 16);
    REQUIRE(upstream.deallocate_calls == 1u);

    ArenaRef selected{arena};
    ArenaMemoryResource dynamic_resource{selected, &upstream};
    void* extra = dynamic_resource.allocate(kOverflowBytes, kOverflowAlign);
    CHECK_FALSE(selected.owns(extra));
    CHECK(upstream.allocate_calls == 2);
    dynamic_resource.deallocate(extra, kOverflowBytes, kOverflowAlign);
    CHECK(upstream.returned_allocation);
    CHECK(upstream.deallocate_calls == 2);
}

TEST_CASE("arena: direct_typed_operations_and_generic_scope") {
    alignas(64) std::array<byte, 512> linear_storage{};
    LinearArena linear{MutByteSpan{linear_storage}};
    {
        ArenaScope scope{linear};
        u32* values = linear.alloc<u32>(4);
        REQUIRE(values != nullptr);
        for (u32 i = 0; i < 4; ++i) values[i] = 20u + i;

        const MutSpan<u16> span = linear.alloc_span<u16>(8);
        REQUIRE(span.size() == 8u);
        REQUIRE(span.data() != nullptr);
        for (usize i = 0; i < span.size(); ++i) span[i] = static_cast<u16>(i + 1u);

        const ZStrView text = linear.dup_string("linear_scope");
        REQUIRE(text == "linear_scope");
        REQUIRE(text.c_str()[text.size()] == '\0');

        const void* const linear_value_ptr = values;
        const void* const linear_span_ptr = span.data();
        REQUIRE(linear.owns(linear_value_ptr));
        REQUIRE(linear.owns(linear_span_ptr));
        REQUIRE_FALSE(linear.owns(nullptr));
        REQUIRE_FALSE(linear.owns(static_cast<const void*>(linear_storage.data() + linear_storage.size())));
        REQUIRE((values[3] == 23u && span[7] == 8u));
        REQUIRE(linear.used() > 0u);
    }
    REQUIRE(linear.used() == 0u);

    VirtualArena virtual_arena{
        VirtualArenaConfig{usize{2} * 1024 * 1024, usize{64} * 1024, "typed_scope", MemTag::General}};
    {
        ArenaScope scope{virtual_arena};
        u64* values = virtual_arena.alloc<u64>(3);
        REQUIRE(values != nullptr);
        values[0] = 7u;
        values[2] = 0x0123456789ABCDEFULL;

        const MutSpan<u32> span = virtual_arena.alloc_span<u32>(5);
        REQUIRE(span.size() == 5u);
        REQUIRE(span.data() != nullptr);
        span[4] = 4444u;

        const ZStrView text = virtual_arena.dup_string("virtual_scope");
        REQUIRE(text == "virtual_scope");
        REQUIRE(text.c_str()[text.size()] == '\0');

        const void* const virtual_value_ptr = values;
        const void* const virtual_span_ptr = span.data();
        REQUIRE(virtual_arena.owns(virtual_value_ptr));
        REQUIRE(virtual_arena.owns(virtual_span_ptr));
        REQUIRE_FALSE(virtual_arena.owns(nullptr));
        REQUIRE_FALSE(virtual_arena.owns(static_cast<const void*>(&linear_storage)));
        REQUIRE((values[0] == 7u && values[2] == 0x0123456789ABCDEFULL && span[4] == 4444u));
        REQUIRE(virtual_arena.used() > 0u);
    }
    REQUIRE(virtual_arena.used() == 0u);
}

TEST_CASE("arena: foreign_marks_are_ignored") {
    alignas(64) std::array<byte, 1024> storage_a{};
    alignas(64) std::array<byte, 1024> storage_b{};
    LinearArena arena_a{MutByteSpan{storage_a}};
    LinearArena arena_b{MutByteSpan{storage_b}};

    u32* keep_a = arena_a.alloc<u32>(4);
    u32* keep_b = arena_b.alloc<u32>(4);
    REQUIRE((keep_a != nullptr && keep_b != nullptr));
    keep_a[0] = 0x11111111u;
    keep_b[0] = 0x22222222u;

    const usize prefix_a = arena_a.used();
    const usize prefix_b = arena_b.used();
    const ArenaMark mark_a = arena_a.mark();
    const ArenaMark mark_b = arena_b.mark();

    REQUIRE(arena_a.alloc<u32>(16) != nullptr);
    REQUIRE(arena_b.alloc<u32>(16) != nullptr);
    const usize used_a = arena_a.used();
    const usize used_b = arena_b.used();

    arena_a.rewind({});
    CHECK(arena_a.used() == used_a);
    arena_a.rewind(mark_b);
    arena_b.rewind(mark_a);
    REQUIRE((arena_a.used() == used_a && arena_b.used() == used_b));
    REQUIRE((keep_a[0] == 0x11111111u && keep_b[0] == 0x22222222u));

    VirtualArena virtual_arena{
        VirtualArenaConfig{usize{2} * 1024 * 1024, usize{64} * 1024, "foreign", MemTag::General}};
    u32* keep_v = virtual_arena.alloc<u32>(4);
    REQUIRE(keep_v != nullptr);
    keep_v[0] = 0x33333333u;
    const ArenaMark mark_v = virtual_arena.mark();
    const usize prefix_v = virtual_arena.used();

    REQUIRE(virtual_arena.alloc<u32>(16) != nullptr);
    const usize used_v = virtual_arena.used();

    virtual_arena.rewind({});
    CHECK(virtual_arena.used() == used_v);
    virtual_arena.rewind(mark_a);
    arena_a.rewind(mark_v);
    REQUIRE((virtual_arena.used() == used_v && arena_a.used() == used_a));
    REQUIRE((keep_v[0] == 0x33333333u && keep_a[0] == 0x11111111u));

    arena_a.rewind(mark_a);
    arena_b.rewind(mark_b);
    virtual_arena.rewind(mark_v);
    REQUIRE((arena_a.used() == prefix_a && arena_b.used() == prefix_b && virtual_arena.used() == prefix_v));
    REQUIRE((keep_a[0] == 0x11111111u && keep_b[0] == 0x22222222u && keep_v[0] == 0x33333333u));
}

TEST_CASE("arena: reset and move invalidate marks even when offsets are reused") {
    const auto reuse = [](auto& arena) {
        const auto start = arena.mark();
        REQUIRE(arena.template alloc<u32>(2));
        arena.reset();
        REQUIRE(arena.template alloc<u32>(4));
        const auto used = arena.used();
        arena.rewind(start);
        CHECK(arena.used() == used);
    };
    alignas(64) std::array<byte, 64> storage{};
    LinearArena linear{MutByteSpan{storage}};
    VirtualArena source;
    reuse(linear);
    reuse(source);

    VirtualArena target;
    const auto old_target = target.mark();
    const auto old_source = source.mark();
    REQUIRE(source.alloc<u32>(8));
    const auto used = source.used();
    std::swap(target, source);
    target.rewind(old_target);
    target.rewind(old_source);
    CHECK(target.used() == used);
    CHECK(target.high_water() == used);
    CHECK(source.used() == 0);
    source = std::move(target);
    source.rewind(old_source);
    CHECK(source.used() == used);
}

TEST_CASE("arena: nested_scratch_third_guard_with_both_conflicts") {
    std::optional<ScratchGuard> g1 = acquire_scratch();
    VirtualArena& a1 = g1->arena();
    u32* p1 = a1.alloc<u32>(4);
    REQUIRE(p1 != nullptr);
    p1[0] = 101u;

    const std::array<const VirtualArena*, 1> conflicts_g1{&a1};
    std::optional<ScratchGuard> g2 = acquire_scratch(conflicts_g1);
    VirtualArena& a2 = g2->arena();
    REQUIRE(&a2 != &a1);
    u32* p2 = a2.alloc<u32>(4);
    REQUIRE(p2 != nullptr);
    p2[0] = 202u;

    const std::array<const VirtualArena*, 2> conflicts_g1_g2{&a1, &a2};
    std::optional<ScratchGuard> g3 = acquire_scratch(conflicts_g1_g2);
    VirtualArena& a3 = g3->arena();
    REQUIRE(&a3 != &a1);
    REQUIRE(&a3 != &a2);
    u32* p3 = a3.alloc<u32>(4);
    REQUIRE(p3 != nullptr);
    REQUIRE((p3 != p1 && p3 != p2));
    p3[0] = 303u;
    REQUIRE((p1[0] == 101u && p2[0] == 202u && p3[0] == 303u));

    // Independent lifetimes: releasing the middle guard must not disturb its neighbours.
    g2.reset();
    REQUIRE((p1[0] == 101u && p3[0] == 303u));
    u32* p3_more = a3.alloc<u32>(2);
    REQUIRE(p3_more != nullptr);
    p3_more[0] = 505u;
    REQUIRE((p1[0] == 101u && p3[0] == 303u && p3_more[0] == 505u));

    g3.reset();
    REQUIRE(p1[0] == 101u);
    u32* p1_more = a1.alloc<u32>(2);
    REQUIRE(p1_more != nullptr);
    p1_more[0] = 404u;
    REQUIRE((p1[0] == 101u && p1_more[0] == 404u));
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

TEST_CASE("arena: basic_arena_compositions_and_storage_policies") {
    static_assert(!std::is_copy_constructible_v<LinearArena>);
    static_assert(!std::is_move_constructible_v<LinearArena>);
    static_assert(!std::is_copy_constructible_v<InlineArena<64>>);
    static_assert(!std::is_move_constructible_v<InlineArena<64>>);
    static_assert(!std::is_copy_constructible_v<VirtualArena>);
    static_assert(std::is_nothrow_move_constructible_v<VirtualArena>);
    static_assert(std::is_nothrow_move_assignable_v<VirtualArena>);
    static_assert(!std::is_copy_constructible_v<AreaArena>);
    static_assert(std::is_nothrow_move_constructible_v<AreaArena>);
    static_assert(std::same_as<PoolArena<u32>, SlotPool<u32>>);

    // BorrowedStorage / LinearArena
    alignas(64) std::array<byte, 256> raw{};
    BasicArena<BorrowedStorage> borrowed{raw.data(), raw.size()};
    CHECK(borrowed.storage().capacity() == raw.size());
#if defined(ENGINE_CORE_HAS_ASAN)
    CHECK(asan_address_is_poisoned(raw.data()));
#endif
    u32* bval = borrowed.alloc<u32>(4);
    REQUIRE(bval != nullptr);
    bval[0] = 99u;
    CHECK(borrowed.owns(bval));
    borrowed.reset();
    CHECK(borrowed.used() == 0u);
    CHECK(borrowed.remaining() == raw.size());

    // InlineStorage<N, Align> / InlineArena<N, Align>
    InlineArena<256, 64> inline_arena{};
    CHECK(inline_arena.capacity() == 256u);
    CHECK((reinterpret_cast<uptr>(inline_arena.storage().data()) % 64u) == 0u);
#if defined(ENGINE_CORE_HAS_ASAN)
    CHECK(asan_address_is_poisoned(inline_arena.storage().data()));
#endif
    const auto mark = inline_arena.mark();
    u64* ival = inline_arena.alloc<u64>(4);
    REQUIRE(ival != nullptr);
    ival[3] = 0x55AAULL;
    CHECK(inline_arena.owns(ival));
    CHECK(inline_arena.alloc_bytes(512, 16) == nullptr);
    inline_arena.rewind(mark);
#if defined(ENGINE_CORE_HAS_ASAN)
    CHECK(asan_address_is_poisoned(ival));
#endif
    inline_arena.reset();
    CHECK(inline_arena.used() == 0u);

    // VirtualStorage directly via BasicArena<VirtualStorage>
    BasicArena<VirtualStorage> vm{
        VirtualArenaConfig{usize{1024} * 1024, usize{64} * 1024, "direct_vm", MemTag::General}};
    CHECK(StrView{vm.debug_name()} == "direct_vm");
    CHECK(vm.tag() == MemTag::General);
    CHECK(vm.alloc<u32>(4) != nullptr);
    CHECK(vm.committed() >= usize{64} * 1024);
    vm.reset(); // VirtualStorage::kDefaultDecommit == false
    CHECK(vm.used() == 0u);
    CHECK(vm.committed() >= usize{64} * 1024);
    vm.reset(true);
    CHECK(vm.committed() == 0u);

    // AreaArena defaults to decommitting on reset()
    AreaArena area{VirtualArenaConfig{usize{1024} * 1024, usize{64} * 1024, "default_area", MemTag::Area}};
    CHECK(StrView{area.debug_name()} == "default_area");
    CHECK(area.tag() == MemTag::Area);
    CHECK(area.alloc<u32>(16) != nullptr);
    const usize peak = area.high_water();
    CHECK(peak > 0u);
    CHECK(area.committed() >= usize{64} * 1024);
    area.reset(false);
    CHECK(area.used() == 0u);
    CHECK(area.committed() >= usize{64} * 1024);
    CHECK(area.alloc<u32>(16) != nullptr);
    area.reset(); // AreaStorage::kDefaultDecommit == true
    CHECK(area.used() == 0u);
    CHECK(area.committed() == 0u);
    CHECK(area.high_water() == peak);

    // ArenaRef typed helpers without ArenaOperations inheritance
    ArenaRef ref{inline_arena};
    {
        ArenaScope scope{ref};
        u32* rv = ref.alloc<u32>(2);
        const MutSpan<u16> rs = ref.alloc_span<u16>(4);
        const ZStrView rt = ref.dup_string("ref_ok");
        REQUIRE((rv != nullptr && rs.size() == 4u && rt == "ref_ok"));
        CHECK(rt.c_str()[rt.size()] == '\0');
        CHECK(ref.owns(rv));
        CHECK(inline_arena.used() > 0u);
    }
    CHECK(inline_arena.used() == 0u);
}

TEST_CASE("arena: slot_pool_direct_and_const_access") {
    SlotPool<u32> pool{4};
    const auto h1 = pool.create(42u);
    const auto h2 = pool.create(77u);
    const SlotPool<u32>& cpool = pool;
    REQUIRE((cpool.alive(h1) && cpool.alive(h2) && cpool.alive_count() == 2u));
    CHECK(cpool.capacity() >= 2u);
    REQUIRE(cpool.get(h1) != nullptr);
    CHECK(*cpool.get(h1) == 42u);
    CHECK(*cpool.get(h2) == 77u);
    CHECK(pool.destroy(h1));
    CHECK(cpool.get(h1) == nullptr);
    CHECK_FALSE(cpool.alive(h1));
    CHECK(cpool.alive_count() == 1u);
}

} // namespace
