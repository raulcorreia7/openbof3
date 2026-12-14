#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <atomic>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace engine::core;
using namespace engine::core::literals;

void check(bool cond, const char* msg) {
    if (!cond) throw std::runtime_error(msg);
}

void test_types_and_glm() {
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
    check(c.x == 5.0f && c.y == 7.0f && c.z == 9.0f, "Vec3 addition failed");

    const Mat4 ident{1.0f};
    const Vec4 v = ident * Vec4{1.0f, 2.0f, 3.0f, 1.0f};
    check(v.x == 1.0f && v.y == 2.0f && v.z == 3.0f && v.w == 1.0f, "Mat4 identity failed");
}

void test_strid_and_textid() {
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

    check(a == b && a != c, "StrId comparison failed");
    check(valid_text.valid() && !invalid_text.valid(), "TextId validity failed");
}

void test_zstrview_and_smallstr() {
    constexpr ZStrView lit{"hello"};
    static_assert(lit.size() == 5);
    static_assert(!lit.empty());
    static_assert(lit.c_str()[5] == '\0');
    check(std::strcmp(lit.c_str(), "hello") == 0, "ZStrView literal c_str mismatch");

    const Str owned = "world";
    const ZStrView from_str{owned};
    check(from_str.size() == 5 && from_str == "world", "ZStrView from Str mismatch");
    check(from_str.c_str()[5] == '\0', "ZStrView from Str not NUL-terminated");

    const ZStrView from_null{static_cast<cstr>(nullptr)};
    check(from_null.empty() && from_null.c_str()[0] == '\0', "ZStrView nullptr handling failed");

    SmallStr<16> small{"alpha"};
    check(small.size() == 5 && small == "alpha", "SmallStr initial assign failed");
    check(small.zview() == "alpha" && small.c_str()[5] == '\0', "SmallStr zview failed");
    check(small.append("_beta"), "SmallStr append failed");
    check(small == "alpha_beta" && small.size() == 10, "SmallStr appended content mismatch");
    check(!small.append("_overflow_too_long"), "SmallStr overflow should return false");
    check(small == "alpha_beta", "SmallStr mutated on failed append");
    small.clear();
    check(small.empty() && small.c_str()[0] == '\0', "SmallStr clear failed");
}

void test_string_interner_multithreaded() {
    StringInterner interner{usize{4} * 1024 * 1024};

    check(interner.intern("").empty(), "empty intern should return empty StrId");
    check(interner.resolve(StrId{}).empty(), "empty resolve should return empty ZStrView");
    check(interner.resolve("unknown_key"_id).empty(), "unknown resolve should be empty");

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
        threads.emplace_back([&, t]() {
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

    check(!failed.load(), "multithreaded interner check failed");
    const usize expected_count = kStringsPerThread + kThreads * kStringsPerThread;
    check(interner.count() == expected_count, "interner entry count mismatch");

    // Verify global_interner singleton works.
    const StrId gid = global_interner().intern("engine.core.global_test_key");
    check(global_interner().resolve(gid) == "engine.core.global_test_key", "global_interner resolve failed");
}

} // namespace

int main() {
    try {
        test_types_and_glm();
        test_strid_and_textid();
        test_zstrview_and_smallstr();
        test_string_interner_multithreaded();
    } catch (const std::exception& err) {
        std::cerr << err.what() << '\n';
        return 1;
    }
    return 0;
}
