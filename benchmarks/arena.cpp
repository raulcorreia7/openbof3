#include <engine/core/arena.hpp>

#include <array>
#include <cstddef>
#include <cstdlib>
#include <memory_resource>
#include <nanobench.h>

namespace {

using namespace engine::core;
namespace nb = ankerl::nanobench;

constexpr usize kBatchCount = 64;
constexpr usize kMaxAllocSize = 256;
constexpr usize kMaxAlign = 64;
constexpr usize kLinearBytes = usize{64} * 1024;
constexpr usize kVirtualReserveBytes = usize{4} * 1024 * 1024;
constexpr usize kVirtualCommitBytes = usize{64} * 1024;

static_assert(kBatchCount * (kMaxAllocSize + kMaxAlign) <= kLinearBytes, "arena batch can overflow linear storage");
static_assert(kBatchCount * (kMaxAllocSize + kMaxAlign) <= kVirtualReserveBytes, "arena batch can overflow reserve");

[[nodiscard]] constexpr usize batch_alloc_size(usize index) noexcept {
    return usize{32} + (index & usize{7}) * usize{32};
}

[[nodiscard]] constexpr usize batch_alloc_align(usize index) noexcept {
    return usize{8} << (index & usize{3});
}

static_assert(batch_alloc_size(kBatchCount - 1) <= kMaxAllocSize, "batch size pattern exceeds assumed maximum");
static_assert(batch_alloc_align(kBatchCount - 1) <= kMaxAlign, "batch alignment pattern exceeds assumed maximum");

template <class AllocFn> [[nodiscard]] u64 accumulate_batch(AllocFn&& alloc, u32 salt) {
    u64 checksum = 0;
    for (usize i = 0; i < kBatchCount; ++i) {
        const usize size = batch_alloc_size(i);
        const usize alignment = batch_alloc_align(i);
        byte* const ptr = static_cast<byte*>(alloc(size, alignment));
        nb::doNotOptimizeAway(ptr);
        const u8 value = static_cast<u8>((i + salt) & 0xFFu);
        const u8 flipped = static_cast<u8>(value ^ u8{0x5A});
        ptr[0] = static_cast<byte>(value);
        ptr[size - 1] = static_cast<byte>(flipped);
        checksum += static_cast<u64>(reinterpret_cast<uptr>(ptr));
        checksum += static_cast<u64>(std::to_integer<u8>(ptr[0]));
        checksum += static_cast<u64>(std::to_integer<u8>(ptr[size - 1]));
    }
    nb::doNotOptimizeAway(checksum);
    return checksum;
}

template <class Arena> [[nodiscard]] u64 run_arena_batch(Arena& arena, u32 salt) noexcept {
    const ArenaMark mark = arena.mark();
    const u64 checksum =
        accumulate_batch([&arena](usize size, usize alignment) { return arena.alloc_bytes(size, alignment); }, salt);
    arena.rewind(mark);
    return checksum;
}

template <class Arena> [[nodiscard]] u64 run_pmr_batch(std::pmr::memory_resource& resource, Arena& arena, u32 salt) {
    const ArenaMark mark = arena.mark();
    const u64 checksum =
        accumulate_batch([&resource](usize size, usize alignment) { return resource.allocate(size, alignment); }, salt);
    arena.rewind(mark);
    return checksum;
}

template <class Arena> [[nodiscard]] bool arena_batch_fits(Arena& arena) noexcept {
    const ArenaMark mark = arena.mark();
    for (usize i = 0; i < kBatchCount; ++i) {
        if (arena.alloc_bytes(batch_alloc_size(i), batch_alloc_align(i)) == nullptr) {
            arena.rewind(mark);
            return false;
        }
    }
    arena.rewind(mark);
    return true;
}

} // namespace

void bench_arena(ankerl::nanobench::Bench& bench) {
    bench.title("Arena Batch Alloc + Rewind (64 allocs)").unit("batch").warmup(100).minEpochIterations(100);

    alignas(kMaxAlign) std::array<byte, kLinearBytes> linear_storage{};
    LinearArena linear{MutByteSpan{linear_storage}};
    VirtualArena virtual_arena{
        VirtualArenaConfig{kVirtualReserveBytes, kVirtualCommitBytes, "bench_arena", MemTag::General}};
    ArenaRef linear_ref{linear};
    ArenaRef virtual_ref{virtual_arena};
    ArenaMemoryResource linear_pmr{linear};
    ArenaMemoryResource virtual_pmr{virtual_arena};

    if (!arena_batch_fits(linear) || !arena_batch_fits(virtual_arena)) std::abort();
    {
        ScratchGuard outer = acquire_scratch();
        VirtualArena& outer_arena = outer.arena();
        const std::array<const VirtualArena*, 1> conflicts{&outer_arena};
        ScratchGuard inner = acquire_scratch(conflicts);
        if ((&inner.arena() == &outer_arena) || !arena_batch_fits(outer_arena) || !arena_batch_fits(inner.arena())) {
            std::abort();
        }
    }

    bench.run("LinearArena direct", [&] {
        const u64 checksum = run_arena_batch(linear, 1);
        nb::doNotOptimizeAway(checksum);
    });

    bench.run("VirtualArena direct", [&] {
        const u64 checksum = run_arena_batch(virtual_arena, 2);
        nb::doNotOptimizeAway(checksum);
    });

    bench.run("ArenaRef<LinearArena>", [&] {
        const u64 checksum = run_arena_batch(linear_ref, 3);
        nb::doNotOptimizeAway(checksum);
    });

    bench.run("ArenaRef<VirtualArena>", [&] {
        const u64 checksum = run_arena_batch(virtual_ref, 4);
        nb::doNotOptimizeAway(checksum);
    });

    bench.run("PMR<LinearArena>", [&] {
        const u64 checksum = run_pmr_batch(linear_pmr, linear, 5);
        nb::doNotOptimizeAway(checksum);
    });

    bench.run("PMR<VirtualArena>", [&] {
        const u64 checksum = run_pmr_batch(virtual_pmr, virtual_arena, 6);
        nb::doNotOptimizeAway(checksum);
    });

    bench.run("acquire_scratch nested 2 guards", [&] {
        ScratchGuard outer = acquire_scratch();
        VirtualArena& outer_arena = outer.arena();
        const std::array<const VirtualArena*, 1> conflicts{&outer_arena};
        u64 checksum = run_arena_batch(outer_arena, 7);
        {
            ScratchGuard inner = acquire_scratch(conflicts);
            checksum += run_arena_batch(inner.arena(), 8);
        }
        nb::doNotOptimizeAway(checksum);
    });

    // BasicArena modern allocator contract benchmarks vs C heap (malloc/realloc/free).
    bench.title("BasicArena Contract vs C Heap").unit("op").warmup(1000).minEpochIterations(50000);

    constexpr usize kAllocBytes = 256u;
    constexpr usize kGrowBytes = 1024u;

    bench.run("BasicArena alloc (zero-init 256B)", [&] {
        const ArenaMark mark = linear.mark();
        auto* p = linear.alloc<u64>(kAllocBytes / sizeof(u64));
        nb::doNotOptimizeAway(p);
        linear.rewind(mark);
    });

    bench.run("BasicArena alloc_no_zero (256B)", [&] {
        const ArenaMark mark = linear.mark();
        auto* p = linear.alloc_no_zero<u64>(kAllocBytes / sizeof(u64));
        nb::doNotOptimizeAway(p);
        linear.rewind(mark);
    });

    bench.run("BasicArena realloc_bytes O(1) grow 256B->1KiB", [&] {
        const ArenaMark mark = linear.mark();
        void* p = linear.alloc_bytes_no_zero(kAllocBytes, kDefaultAlign);
        p = linear.realloc_bytes(p, kAllocBytes, kGrowBytes, kDefaultAlign);
        nb::doNotOptimizeAway(p);
        linear.rewind(mark);
    });

    bench.run("BasicArena free_last LIFO reuse (256B)", [&] {
        void* p = linear.alloc_bytes_no_zero(kAllocBytes, kDefaultAlign);
        nb::doNotOptimizeAway(p);
        const bool ok = linear.free_last(p);
        nb::doNotOptimizeAway(ok);
    });

    bench.run("std::malloc + std::realloc + std::free (256B->1KiB)", [&] {
        void* p = std::malloc(kAllocBytes);
        void* grown = std::realloc(p, kGrowBytes);
        if (grown != nullptr) p = grown;
        nb::doNotOptimizeAway(p);
        std::free(p);
    });

    bench.run("std::malloc + std::free (256B)", [&] {
        void* p = std::malloc(kAllocBytes);
        nb::doNotOptimizeAway(p);
        std::free(p);
    });
}
