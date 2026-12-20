#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <atomic>
#include <cstring>
#include <doctest/doctest.h>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace engine::core;
using namespace engine::core::literals;

TEST_CASE("types_strings: test_types_and_glm") {
    static_assert(sizeof(Vec2) == 8);
    static_assert(sizeof(Vec3) == 12);
    static_assert(sizeof(Vec4) == 16);
    static_assert(sizeof(IVec3) == 12);
    static_assert(sizeof(UVec4) == 16);
    static_assert(sizeof(Mat3) == 36);
    static_assert(sizeof(Mat4) == 64);
    static_assert(sizeof(Quat) == 16);

    const Vec3 a{1.0f, 2.0f, 3.0f};
    const Vec3 b{4.0f, 5.0f, 6.0f};
    const Vec3 c = a + b;
    REQUIRE_MESSAGE((c.x == 5.0f && c.y == 7.0f && c.z == 9.0f), "Vec3 addition failed");

    const Mat4 ident{1.0f};
    const Vec4 v = ident * Vec4{1.0f, 2.0f, 3.0f, 1.0f};
    REQUIRE_MESSAGE((v.x == 1.0f && v.y == 2.0f && v.z == 3.0f && v.w == 1.0f), "Mat4 identity failed");
}

TEST_CASE("types_strings: test_strid_and_textid") {
    constexpr StrId empty_id{};
    static_assert(empty_id.empty());
    static_assert(!static_cast<bool>(empty_id));

    constexpr StrId a = "player_spawn"_id;
    constexpr StrId b = StrId{"player_spawn"};
    constexpr StrId c = "enemy_spawn"_id;
    static_assert(a == b);
    static_assert(a != c);
    static_assert(!a.empty());
    static_assert(static_cast<bool>(a));
    static_assert(a.hash == hash_str64("player_spawn"));
    static_assert(StrId{StrView{""}}.empty());

    constexpr TextId invalid_text{};
    constexpr TextId valid_text{42u};
    static_assert(!invalid_text.valid());
    static_assert(valid_text.valid());
    static_assert(invalid_text < valid_text);

    REQUIRE_MESSAGE((a == b && a != c), "StrId comparison failed");
    REQUIRE_MESSAGE((valid_text.valid() && !invalid_text.valid()), "TextId validity failed");
}

TEST_CASE("types_strings: test_zstrview_and_smallstr") {
    constexpr ZStrView lit{"hello"};
    static_assert(lit.size() == 5);
    static_assert(!lit.empty());
    static_assert(lit.c_str()[5] == '\0');
    REQUIRE_MESSAGE(std::strcmp(lit.c_str(), "hello") == 0, "ZStrView literal c_str mismatch");

    const Str owned = "world";
    const ZStrView from_str{owned};
    REQUIRE_MESSAGE((from_str.size() == 5 && from_str == "world"), "ZStrView from Str mismatch");
    REQUIRE_MESSAGE(from_str.c_str()[5] == '\0', "ZStrView from Str not NUL-terminated");

    const ZStrView from_null{static_cast<cstr>(nullptr)};
    REQUIRE_MESSAGE((from_null.empty() && from_null.c_str()[0] == '\0'), "ZStrView nullptr handling failed");

    SmallStr<16> small{"alpha"};
    REQUIRE_MESSAGE((small.size() == 5 && small == "alpha"), "SmallStr initial assign failed");
    REQUIRE_MESSAGE((small.zview() == "alpha" && small.c_str()[5] == '\0'), "SmallStr zview failed");
    REQUIRE_MESSAGE(small.append("_beta"), "SmallStr append failed");
    REQUIRE_MESSAGE((small == "alpha_beta" && small.size() == 10), "SmallStr appended content mismatch");
    REQUIRE_MESSAGE(!small.append("_overflow_too_long"), "SmallStr overflow should return false");
    REQUIRE_MESSAGE(small == "alpha_beta", "SmallStr mutated on failed append");
    REQUIRE(small.append("123456"));
    CHECK(small.c_str()[small.capacity()] == '\0');
    CHECK_FALSE(small.append("!"));
    CHECK(small == "alpha_beta123456");
    small.clear();
    REQUIRE_MESSAGE((small.empty() && small.c_str()[0] == '\0'), "SmallStr clear failed");
}

TEST_CASE("types_strings: test_string_interner_multithreaded") {
    StringInterner interner{usize{4} * 1024 * 1024};

    REQUIRE_MESSAGE(interner.intern("").empty(), "empty intern should return empty StrId");
    REQUIRE_MESSAGE(interner.resolve(StrId{}).empty(), "empty resolve should return empty ZStrView");
    REQUIRE_MESSAGE(interner.resolve("unknown_key"_id).empty(), "unknown resolve should be empty");

    constexpr usize kThreads = 8;
    constexpr usize kStringsPerThread = 200;

    std::vector<std::string> shared_strings;
    shared_strings.reserve(kStringsPerThread);
    for (usize i = 0; i < kStringsPerThread; ++i) {
        shared_strings.push_back("shared_asset_key_" + std::to_string(i));
    }

    std::atomic<bool> failed{false};
    std::vector<std::thread> threads;
    threads.reserve(kThreads);

    for (usize t = 0; t < kThreads; ++t) {
        threads.emplace_back([&, t] {
            for (usize i = 0; i < kStringsPerThread; ++i) {
                const StrView sv = shared_strings[i];
                const StrId id = interner.intern(sv);
                if (id != StrId{sv}) {
                    failed.store(true, std::memory_order_relaxed);
                    return;
                }
                const ZStrView resolved = interner.resolve(id);
                if (resolved.view() != sv || resolved.c_str()[resolved.size()] != '\0') {
                    failed.store(true, std::memory_order_relaxed);
                    return;
                }

                const std::string unique_key = "thread_" + std::to_string(t) + "_item_" + std::to_string(i);
                const StrId uid = interner.intern(unique_key);
                const ZStrView ures = interner.resolve(uid);
                if (ures.view() != unique_key) {
                    failed.store(true, std::memory_order_relaxed);
                    return;
                }
            }
        });
    }

    for (std::thread& th : threads) {
        th.join();
    }

    REQUIRE_MESSAGE(!failed.load(), "multithreaded interner check failed");
    const usize expected_count = kStringsPerThread + kThreads * kStringsPerThread;
    REQUIRE_MESSAGE(interner.count() == expected_count, "interner entry count mismatch");

    // Verify global_interner singleton works.
    const StrId gid = global_interner().intern("engine.core.global_test_key");
    REQUIRE_MESSAGE(global_interner().resolve(gid) == "engine.core.global_test_key", "global_interner resolve failed");
}

} // namespace
