#include <engine/core/core.hpp>

#include <doctest/doctest.h>
#include <type_traits>

namespace {

using namespace core;

i32 AddFree(i32 a, i32 b) {
    return a + b;
}

void AccumulateVoid(i32& total, i32 delta) {
    total += delta;
}

struct Multiplier {
    i32 factor = 3;
    i32 operator()(i32 value) const { return value * factor; }
};

i32 ApplyBinary(FnView<i32(i32, i32)> fn, i32 lhs, i32 rhs) {
    return fn ? fn(lhs, rhs) : -1;
}

TEST_CASE("fn_view: empty_null_and_trivially_copyable") {
    static_assert(std::is_trivially_copyable_v<FnView<i32(i32, i32)>>);
    static_assert(sizeof(FnView<void()>) == sizeof(void*) * 2u);

    const FnView<i32(i32, i32)> empty{};
    CHECK_FALSE(static_cast<bool>(empty));
    CHECK(empty == nullptr);
    CHECK(ApplyBinary(empty, 2, 3) == -1);

    const FnView<i32(i32, i32)> null_view{nullptr};
    CHECK_FALSE(static_cast<bool>(null_view));
    CHECK(null_view == nullptr);

    i32 (*null_fn)(i32, i32) = nullptr;
    const FnView<i32(i32, i32)> from_null_fn{null_fn};
    CHECK_FALSE(static_cast<bool>(from_null_fn));
}

TEST_CASE("fn_view: function_pointers_lambdas_and_const_functors") {
    const FnView<i32(i32, i32)> free_view{&AddFree};
    REQUIRE(static_cast<bool>(free_view));
    CHECK(free_view(4, 9) == 13);
    CHECK(ApplyBinary(&AddFree, 10, 5) == 15);

    i32 bias = 7;
    auto capture = [bias](i32 a, i32 b) { return a * b + bias; };
    CHECK(ApplyBinary(capture, 3, 4) == 19);

    i32 running = 0;
    auto mutating = [&running](i32 step) mutable { running += step; };
    const FnView<void(i32)> mut_view{mutating};
    mut_view(5);
    mut_view(8);
    CHECK(running == 13);

    const Multiplier mult{6};
    const FnView<i32(i32)> functor_view{mult};
    CHECK(functor_view(7) == 42);

    i32 void_total = 10;
    const FnView<void(i32&, i32)> void_fn{&AccumulateVoid};
    void_fn(void_total, 15);
    CHECK(void_total == 25);
}

} // namespace
