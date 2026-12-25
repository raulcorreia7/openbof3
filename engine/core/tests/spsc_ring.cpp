#include <engine/core/memory/spsc_ring.hpp>

#include <atomic>
#include <doctest/doctest.h>
#include <thread>
#include <type_traits>

namespace {

using namespace core;

struct Payload {
    u32 sequence = 0;
    u32 checksum = 0;
};

TEST_CASE("spsc_ring: boundaries and non-copy/move") {
    static_assert(!std::is_copy_constructible_v<SPSCRingBuffer<u32, 4>>);
    static_assert(!std::is_copy_assignable_v<SPSCRingBuffer<u32, 4>>);
    static_assert(!std::is_move_constructible_v<SPSCRingBuffer<u32, 4>>);
    static_assert(!std::is_move_assignable_v<SPSCRingBuffer<u32, 4>>);

    SPSCRingBuffer<u32, 4> ring;
    CHECK(ring.capacity() == 3u);
    CHECK(ring.size() == 0u);
    CHECK(ring.FreeSpace() == 3u);

    u32 out = 0xDEADBEEFu;
    CHECK_FALSE(ring.Pop(out));
    CHECK(out == 0xDEADBEEFu);

    CHECK(ring.Push(10u));
    CHECK(ring.Push(20u));
    CHECK(ring.Push(30u));
    CHECK_FALSE(ring.Push(40u));
    CHECK(ring.size() == 3u);
    CHECK(ring.FreeSpace() == 0u);

    REQUIRE(ring.Pop(out));
    CHECK(out == 10u);
    REQUIRE(ring.Pop(out));
    CHECK(out == 20u);
    REQUIRE(ring.Pop(out));
    CHECK(out == 30u);
    CHECK_FALSE(ring.Pop(out));
    CHECK(out == 30u);
    CHECK(ring.size() == 0u);
    CHECK(ring.FreeSpace() == 3u);
}

TEST_CASE("spsc_ring: fifo ordering across index wrap") {
    SPSCRingBuffer<u32, 8> ring;
    u32 next_push = 0;
    u32 next_pop = 0;

    for (u32 step = 0; step < 1000u; ++step) {
        const bool pushed = ring.Push(next_push);
        if (pushed) {
            ++next_push;
        } else {
            CHECK(ring.FreeSpace() == 0u);
        }
        CHECK(ring.size() == next_push - next_pop);
        CHECK(ring.FreeSpace() == 7u - (next_push - next_pop));

        if (step % 2u == 1u) {
            u32 out = 0xFFFFFFFFu;
            const bool popped = ring.Pop(out);
            if (popped) {
                CHECK(out == next_pop);
                ++next_pop;
            } else {
                CHECK(ring.size() == 0u);
            }
        }
    }

    u32 out = 0;
    while (ring.Pop(out)) {
        CHECK(out == next_pop);
        ++next_pop;
    }
    CHECK(next_pop == next_push);
    CHECK(next_push > 7u);
    CHECK(ring.size() == 0u);
}

TEST_CASE("spsc_ring: two threads preserve order and visibility") {
    constexpr u32 kTotal = 200000u;
    SPSCRingBuffer<Payload, 64> ring;
    std::atomic<bool> producer_done{false};

    std::thread producer([&] {
        for (u32 seq = 0; seq < kTotal; ++seq) {
            const Payload payload{seq, seq ^ 0xA5A5A5A5u};
            while (!ring.Push(payload)) {
                std::this_thread::yield();
            }
        }
        producer_done.store(true, std::memory_order_release);
    });

    u32 next_expected = 0;
    u32 received = 0;
    bool order_ok = true;
    Payload out{};
    while (next_expected < kTotal) {
        if (!ring.Pop(out)) {
            if (producer_done.load(std::memory_order_acquire)) {
                if (!ring.Pop(out)) {
                    break;
                }
            } else {
                std::this_thread::yield();
                continue;
            }
        }
        if (out.sequence != next_expected || out.checksum != (next_expected ^ 0xA5A5A5A5u)) {
            order_ok = false;
            break;
        }
        ++next_expected;
        ++received;
    }

    producer.join();
    CHECK(order_ok);
    CHECK(received == kTotal);
    CHECK(next_expected == kTotal);
    CHECK(ring.size() == 0u);
}

} // namespace
