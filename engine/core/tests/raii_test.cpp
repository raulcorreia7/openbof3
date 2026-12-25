#include <engine/core/memory/heap_box.hpp>
#include <engine/core/raii/raii.hpp>

#include <doctest/doctest.h>
#include <stdexcept>

TEST_CASE("core::raii ScopeExit runs on scope exit unless released") {
    int count = 0;
    {
        auto guard = core::raii::MakeScopeExit([&] { ++count; });
        CHECK(guard.Active());
    }
    CHECK(count == 1);

    {
        auto guard = core::raii::MakeScopeExit([&] { ++count; });
        guard.Release();
        CHECK_FALSE(guard.Active());
    }
    CHECK(count == 1);

    {
        auto guard1 = core::raii::MakeScopeExit([&] { ++count; });
        auto guard2 = std::move(guard1);
        CHECK_FALSE(guard1.Active()); // NOLINT(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
        CHECK(guard2.Active());
    }
    CHECK(count == 2);
}

TEST_CASE("core::raii ScopeFail and ScopeSuccess distinguish normal vs unwinding exits") {
    int fail_runs = 0;
    int success_runs = 0;

    {
        auto on_fail = core::raii::MakeScopeFail([&] { ++fail_runs; });
        auto on_ok = core::raii::MakeScopeSuccess([&] { ++success_runs; });
        CHECK(on_fail.Active());
        CHECK(on_ok.Active());
    }
    CHECK(fail_runs == 0);
    CHECK(success_runs == 1);

    bool caught = false;
    try {
        auto on_fail = core::raii::MakeScopeFail([&] { ++fail_runs; });
        auto on_ok = core::raii::MakeScopeSuccess([&] { ++success_runs; });
        CHECK(on_fail.Active());
        CHECK(on_ok.Active());
        throw std::runtime_error("boom");
    } catch (const std::runtime_error&) {
        caught = true;
    }
    CHECK(caught);
    CHECK(fail_runs == 1);
    CHECK(success_runs == 1);
}

TEST_CASE("core::raii UniqueResource manages handle lifetime and checked invalid sentinel") {
    int closed_handle = -1;
    {
        auto res = core::raii::MakeUniqueResource(42, [&](int h) { closed_handle = h; });
        CHECK(res.Active());
        CHECK(res.Get() == 42);
        auto moved = std::move(res);
        CHECK_FALSE(res.Active()); // NOLINT(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
        CHECK(moved.Get() == 42);
    }
    CHECK(closed_handle == 42);

    int invalid_closed = 0;
    {
        auto invalid = core::raii::MakeUniqueResourceChecked(-1, -1, [&](int) { ++invalid_closed; });
        CHECK_FALSE(invalid.Active());
        CHECK_FALSE(static_cast<bool>(invalid));
    }
    CHECK(invalid_closed == 0);

    int released_closed = 0;
    int taken = 0;
    {
        auto res = core::raii::MakeUniqueResource(77, [&](int) { ++released_closed; });
        taken = res.Release();
        CHECK_FALSE(res.Active());
    }
    CHECK(taken == 77);
    CHECK(released_closed == 0);
}

TEST_CASE("core::raii ScopedValue and ScopedCounter restore state on exit") {
    int mode = 10;
    {
        core::raii::ScopedValue guard{mode, 25};
        CHECK(mode == 25);
        CHECK(guard.Saved() == 10);
    }
    CHECK(mode == 10);

    {
        core::raii::ScopedValue guard{mode, 99};
        guard.Release();
    }
    CHECK(mode == 99);

    core::usize depth = 0;
    {
        core::raii::ScopedCounter c1{depth};
        CHECK(depth == 1);
        {
            core::raii::ScopedCounter c2{depth};
            CHECK(depth == 2);
        }
        CHECK(depth == 1);
    }
    CHECK(depth == 0);
}

TEST_CASE("core::HeapBox routes allocations through core::HeapAlloc/HeapFree with ScopeFail rollback") {
    int destroyed = 0;
    struct Tracked {
        int value = 0;
        int* destroyed_count = nullptr;
        Tracked(int v, int* d) : value(v), destroyed_count(d) {}
        ~Tracked() {
            if (destroyed_count != nullptr) ++(*destroyed_count);
        }
    };

    {
        auto box = core::MakeHeapBox<Tracked>(123, &destroyed);
        REQUIRE(box != nullptr);
        CHECK(box->value == 123);
        auto moved = std::move(box);
        CHECK(box == nullptr);
        CHECK(moved->value == 123);
    }
    CHECK(destroyed == 1);

    struct Throwing {
        explicit Throwing(bool should_throw) {
            if (should_throw) throw std::runtime_error("ctor failed");
        }
    };
    CHECK_THROWS_AS((void)core::MakeHeapBox<Throwing>(true), std::runtime_error);
}
