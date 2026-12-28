#include <engine/core/math.hpp>
#include <engine/core/strings.hpp>

#include <atomic>
#include <cstring>
#include <doctest/doctest.h>
#include <limits>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace core;
using namespace core::literals;

TEST_CASE("types_strings: test_fp_epsilon_helpers") {
    static_assert(kEpsilon<f32> == 1e-5f);
    static_assert(kEpsilon<f64> == 1e-9);

    static_assert(NearZero(0.0f));
    static_assert(NearZero(1e-6f));
    static_assert(NearZero(-1e-6f));
    static_assert(NearZero(kEpsilon<f32>));
    static_assert(NearZero(-kEpsilon<f32>));
    static_assert(!NearZero(2e-5f));
    static_assert(!NearZero(-2e-5f));
    static_assert(NearZero(0.005f, 0.01f));
    static_assert(!NearZero(0.02f, 0.01f));

    static_assert(NearZero(0.0));
    static_assert(NearZero(1e-10));
    static_assert(!NearZero(1e-8));

    static_assert(NearlyEqual(1.0f, 1.0f));
    static_assert(NearlyEqual(1.0f, 1.0f + 5e-6f));
    static_assert(!NearlyEqual(1.0f, 1.0f + 5e-5f));
    static_assert(NearlyEqual(1.0, 1.0 + 5e-10));
    static_assert(!NearlyEqual(1.0, 1.0 + 5e-9));
    static_assert(NearlyEqual(10.0f, 10.5f, 0.5f));
    static_assert(!NearlyEqual(10.0f, 10.6f, 0.5f));

    const f32 nan_f32 = std::numeric_limits<f32>::quiet_NaN();
    const f64 nan_f64 = std::numeric_limits<f64>::quiet_NaN();
    CHECK_FALSE(NearZero(nan_f32));
    CHECK_FALSE(NearZero(nan_f64));
    CHECK_FALSE(NearlyEqual(nan_f32, nan_f32));
    CHECK_FALSE(NearlyEqual(nan_f32, 0.0f));
    CHECK_FALSE(NearlyEqual(nan_f64, nan_f64));
    CHECK_FALSE(NearlyEqual(0.0, nan_f64));
}

TEST_CASE("types_strings: test_strid_and_textid") {
    constexpr StrID kEmptyId{};
    static_assert(kEmptyId.empty());
    static_assert(!static_cast<bool>(kEmptyId));

    constexpr StrID kA = "player_spawn"_id;
    constexpr StrID kB = StrID{"player_spawn"};
    constexpr StrID kC = "enemy_spawn"_id;
    static_assert(kA == kB);
    static_assert(kA != kC);
    static_assert(!kA.empty());
    static_assert(static_cast<bool>(kA));
    static_assert(kA.hash == HashStr64("player_spawn"));
    static_assert(StrID{StrView{""}}.empty());

    constexpr TextID kInvalidText{};
    constexpr TextID kValidText{42u};
    static_assert(!kInvalidText.Valid());
    static_assert(kValidText.Valid());
    static_assert(kInvalidText < kValidText);

    REQUIRE_MESSAGE((kA == kB && kA != kC), "StrID comparison failed");
    REQUIRE_MESSAGE((kValidText.Valid() && !kInvalidText.Valid()), "TextID validity failed");
}

TEST_CASE("types_strings: test_zstrview_and_smallstr") {
    constexpr ZStrView kLit{"hello"};
    static_assert(kLit.size() == 5);
    static_assert(!kLit.empty());
    static_assert(kLit.CStr()[5] == '\0');
    REQUIRE_MESSAGE(std::strcmp(kLit.CStr(), "hello") == 0, "ZStrView literal c_str mismatch");

    const Str owned = "world";
    const ZStrView from_str{owned};
    REQUIRE_MESSAGE((from_str.size() == 5 && from_str == "world"), "ZStrView from Str mismatch");
    REQUIRE_MESSAGE(from_str.CStr()[5] == '\0', "ZStrView from Str not NUL-terminated");

    const ZStrView from_null{static_cast<cstr>(nullptr)};
    REQUIRE_MESSAGE((from_null.empty() && from_null.CStr()[0] == '\0'), "ZStrView nullptr handling failed");

    SmallStr<16> small{"alpha"};
    REQUIRE_MESSAGE((small.size() == 5 && small == "alpha"), "SmallStr initial assign failed");
    REQUIRE_MESSAGE((small.Zview() == "alpha" && small.CStr()[5] == '\0'), "SmallStr zview failed");
    REQUIRE_MESSAGE(small.Append("_beta"), "SmallStr append failed");
    REQUIRE_MESSAGE((small == "alpha_beta" && small.size() == 10), "SmallStr appended content mismatch");
    REQUIRE_MESSAGE(!small.Append("_overflow_too_long"), "SmallStr overflow should return false");
    REQUIRE_MESSAGE(small == "alpha_beta", "SmallStr mutated on failed append");
    REQUIRE(small.Append("123456"));
    CHECK(small.CStr()[small.capacity()] == '\0');
    CHECK_FALSE(small.Append("!"));
    CHECK(small == "alpha_beta123456");
    small.clear();
    REQUIRE_MESSAGE((small.empty() && small.CStr()[0] == '\0'), "SmallStr clear failed");
}

TEST_CASE("types_strings: test_string_interner_multithreaded") {
    StringInterner interner{usize{4} * 1024 * 1024};

    REQUIRE_MESSAGE(interner.Intern("").empty(), "empty intern should return empty StrID");
    REQUIRE_MESSAGE(interner.Resolve(StrID{}).empty(), "empty resolve should return empty ZStrView");
    REQUIRE_MESSAGE(interner.Resolve("unknown_key"_id).empty(), "unknown resolve should be empty");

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
                const StrID id = interner.Intern(sv);
                if (id != StrID{sv}) {
                    failed.store(true, std::memory_order_relaxed);
                    return;
                }
                const ZStrView resolved = interner.Resolve(id);
                if (resolved.View() != sv || resolved.CStr()[resolved.size()] != '\0') {
                    failed.store(true, std::memory_order_relaxed);
                    return;
                }

                const std::string unique_key = "thread_" + std::to_string(t) + "_item_" + std::to_string(i);
                const StrID uid = interner.Intern(unique_key);
                const ZStrView ures = interner.Resolve(uid);
                if (ures.View() != unique_key) {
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
    REQUIRE_MESSAGE(interner.Count() == expected_count, "interner entry count mismatch");

    // Verify global_interner singleton works.
    const StrID gid = GlobalInterner().Intern("engine.core.global_test_key");
    REQUIRE_MESSAGE(GlobalInterner().Resolve(gid) == "engine.core.global_test_key", "global_interner resolve failed");
}

TEST_CASE("types_strings: test_string_interner_hash_collision_no_aliasing") {
    // 8-byte preimage whose 64-bit FNV-1a hash is exactly 0; appending NULs before "A" produces distinct
    // strings with identical non-zero 64-bit FNV-1a hashes.
    const StrView zero_hash("\xd5\x6b\xb9\x53\x42\x87\x08\x36", 8);
    const StrView s1("\xd5\x6b\xb9\x53\x42\x87\x08\x36"
                     "A",
                     9);
    const StrView s2("\xd5\x6b\xb9\x53\x42\x87\x08\x36\x00"
                     "A",
                     10);
    const StrView s3("\xd5\x6b\xb9\x53\x42\x87\x08\x36\x00\x00"
                     "A",
                     11);

    REQUIRE(HashStr64(zero_hash) == 0u);
    REQUIRE(HashStr64(s1) != 0u);
    REQUIRE(HashStr64(s1) == HashStr64(s2));
    REQUIRE(HashStr64(s2) == HashStr64(s3));

    StringInterner interner{usize{1} * 1024 * 1024};
    const StrID id1 = interner.Intern(s1);
    const StrID id2 = interner.Intern(s2);
    const StrID id3 = interner.Intern(s3);
    const StrID id0 = interner.Intern(zero_hash);

    CHECK_FALSE(id1.empty());
    CHECK_FALSE(id2.empty());
    CHECK_FALSE(id3.empty());
    CHECK_FALSE(id0.empty());
    CHECK(id1 != id2);
    CHECK(id2 != id3);
    CHECK(id1 != id3);
    CHECK(id0 != id1);

    CHECK(interner.Resolve(id1).View() == s1);
    CHECK(interner.Resolve(id2).View() == s2);
    CHECK(interner.Resolve(id3).View() == s3);
    CHECK(interner.Resolve(id0).View() == zero_hash);

    // Re-interning colliding strings returns their exact canonical StrIDs idempotently.
    CHECK(interner.Intern(s1) == id1);
    CHECK(interner.Intern(s2) == id2);
    CHECK(interner.Intern(s3) == id3);
    CHECK(interner.Intern(zero_hash) == id0);
    CHECK(interner.Count() == 4u);
}

TEST_CASE("types_strings: ascii helpers") {
    static_assert(IsAsciiSpace(' ') && IsAsciiSpace('\t') && IsAsciiSpace('\r') && IsAsciiSpace('\n'));
    static_assert(IsAsciiSpace('\v') && IsAsciiSpace('\f') && !IsAsciiSpace('a'));
    static_assert(IsAsciiDigit('0') && IsAsciiDigit('9') && !IsAsciiDigit('a'));
    static_assert(IsAsciiAlpha('a') && IsAsciiAlpha('Z') && !IsAsciiAlpha('5'));
    static_assert(IsAsciiHex('0') && IsAsciiHex('9') && IsAsciiHex('a') && IsAsciiHex('F') && !IsAsciiHex('g'));
    static_assert(ToLowerAscii('A') == 'a' && ToLowerAscii('z') == 'z' && ToLowerAscii('!') == '!');
    static_assert(ToUpperAscii('a') == 'A' && ToUpperAscii('Z') == 'Z' && ToUpperAscii('9') == '9');
    static_assert(TrimAscii(" \t\r\nhello world \f\v ") == "hello world");
    static_assert(TrimAscii("   \t\n").empty());
    static_assert(EqualsIgnoreCaseAscii("EngineCore", "enginecore"));
    static_assert(!EqualsIgnoreCaseAscii("EngineCore", "engine"));
    static_assert(!EqualsIgnoreCaseAscii("EngineCore", "enginecorx"));

    CHECK(ToLowerAscii("HeLLo-123\xC3\xA9") == "hello-123\xC3\xA9");
    CHECK(ToUpperAscii("HeLLo-123\xC3\xA9") == "HELLO-123\xC3\xA9");
}

} // namespace
