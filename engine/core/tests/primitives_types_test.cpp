#include <engine/core/achievements.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/checked.hpp>
#include <engine/core/core.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/math/primitives.hpp>
#include <engine/core/memory/heap_box.hpp>
#include <engine/core/raii/raii.hpp>
#include <engine/core/record.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <doctest/doctest.h>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <type_traits>
#include <vector>

namespace {

using namespace core;
using namespace core::literals;

TEST_CASE("primitives: checked arithmetic, bytes, hash, and Handle") {
    constexpr auto kU32Max = std::numeric_limits<u32>::max();
    constexpr auto kI64Max = std::numeric_limits<i64>::max();
    constexpr auto kI64Min = std::numeric_limits<i64>::min();
    static_assert(CheckedAdd<u32>(kU32Max - 1u, 1u) == kU32Max && !CheckedAdd<u32>(kU32Max, 1u));
    static_assert(CheckedMul<u32>(kU32Max, 1u) == kU32Max && !CheckedMul<u32>(kU32Max, 2u));
    static_assert(SaturatingAdd<i64>(kI64Max, 1) == kI64Max && SaturatingAdd<i64>(kI64Min, -1) == kI64Min);
    static_assert(SaturatingSub<u64>(0u, 1u) == 0u && SaturatingMul<i64>(kI64Min, -1) == kI64Max);
    auto sat_check = [](auto v) { return SaturatingAdd(v, v) + SaturatingMul(v, v); };
    CHECK(sat_check(i32{2}) == 8);
    CHECK((CheckedAlignUp<u64>(1u, 2048u) == 2048u && !CheckedAlignUp<u32>(kU32Max - 2046u, 2048u) &&
           !CheckedAlignUp<u32>(5u, 0u) && !CheckedCast<u32>(-1) && !CheckedCast<i8>(128)));

    constexpr std::array<u8, 9> kRaw{0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99};
    static_assert(LoadLe<u32>(kRaw.data()) == 0x44332211u && LoadBe<u32>(kRaw.data()) == 0x11223344u);
    const std::span<const u8> v(kRaw);
    CHECK((ReadLe<u32>(v, 5u) == 0x99887766u && !ReadLe<u32>(v, 6u) &&
           !ReadLe<u8>(v, std::numeric_limits<usize>::max())));
    std::array<byte, 6> out{};
    CHECK((WriteLe<u32>(std::span{out}, 1u, 0xa1b2c3d4u) && out[1] == byte{0xd4} && out[4] == byte{0xa1} &&
           !WriteLe<u32>(std::span{out}, 3u, 0xffffffffu)));

    ByteReader r{std::span<const u8>{kRaw}.first(7u)};
    CHECK((r.Le<u16>() == 0x2211u && r.Be<u32>() == 0x33445566u && !r.Le<u16>() && !r.Take(2u) && r.Position() == 6u &&
           r.Take(1u).has_value() && r.Remaining() == 0u));

    static_assert(Fnv1a64(std::span<const char>{}) == 0xcbf29ce484222325ULL);
    static_assert(Crc32Str("123456789") == 0xCBF43926u);
    const std::array<u16, 2u> le16{0x1234u, 0x5678u};
    CHECK(Fnv1a64Le16(std::span<const u16>{le16}) != 0u);
    CHECK(Fnv1a64Update(Fnv1a64(std::span{std::string_view("foo")}), std::span{std::string_view("bar")}) ==
          Fnv1a64(std::span{std::string_view("foobar")}));
    CHECK(Crc32Update(Crc32(std::span{std::string_view("1234")}), std::span{std::string_view("56789")}) == 0xCBF43926u);

    struct EntityTag {};
    using EH = Handle<EntityTag>;
    static_assert(sizeof(EH) == 8 && std::is_trivially_copyable_v<EH>);
    constexpr EH kH1{42u, 7u};
    static_assert(!EH{}.Valid() && kH1.Valid() && EH::Unpack(kH1.Packed()) == kH1);
}

TEST_CASE("core: AchievementRegistry, ray/triangle, RAII, and HeapBox") {
    AchievementRegistry reg{};
    const StrID id_a("ach.first");
    const StrID id_b("ach.ten");
    const StrID id_max("ach.max");
    CHECK(reg.Register({.id = id_a, .title = "First", .description = "First", .target_progress = 1}));
    CHECK_FALSE(reg.Register({.id = id_a, .title = "Dup", .description = "Dup", .target_progress = 1}));
    CHECK(reg.Register({.id = id_b, .title = "Ten", .description = "Ten", .target_progress = 10}));
    std::vector<StrID> drained_ids;
    std::vector<Str> drained_toasts;
    CHECK((!reg.Increment(id_b, 4, 10u) && reg.Increment(id_b, 6, 20u) && reg.Unlock(id_a, 30u) &&
           reg.UnlockedCount() == 2u && reg.TotalCount() == 2u && reg.NotificationsEnabled() &&
           reg.HasPendingUnlocks() && reg.HasPendingToasts()));
    reg.DrainNewlyUnlocked(drained_ids);
    reg.DrainAllToasts(drained_toasts);
    CHECK(drained_ids.size() == 2u);
    reg.SetNotificationsEnabled(false);
    CHECK_FALSE(reg.NotificationsEnabled());
    const auto snap = reg.CaptureState();
    reg.ResetProgress();
    CHECK(reg.UnlockedCount() == 0u);
    reg.RestoreState(snap);
    CHECK((reg.UnlockedCount() == 2u && reg.IsUnlocked(id_a) && reg.IsUnlocked(id_b)));
    constexpr i64 kI64Max = std::numeric_limits<i64>::max();
    CHECK((reg.Register({.id = id_max, .title = "Max", .description = "Boundary", .target_progress = kI64Max}) &&
           !reg.Increment(id_max, kI64Max - 5, 40u) && reg.Increment(id_max, kI64Max, 50u) &&
           reg.Progress(id_max)->current == kI64Max));

    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    const Plane fl{Vec3{0.0f, 1.0f, 0.0f}, 0.0f};
    const Triangle3D tri{Vec3{-1.0f, -1.0f, 0.0f}, Vec3{1.0f, -1.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}};
    CHECK(IntersectRayPlane(Ray{Vec3{0.0f, 5.0f, 0.0f}, Vec3{0.0f, -1.0f, 0.0f}}, fl).value_or(-1.0f) ==
          doctest::Approx(5.0f));
    CHECK_FALSE(IntersectRayPlane(Ray{Vec3{nan, 5.0f, 0.0f}, Vec3{0.0f, -1.0f, 0.0f}}, fl).has_value());
    CHECK(IntersectRayTriangle(Ray{Vec3{0.0f, 0.0f, 3.0f}, Vec3{0.0f, 0.0f, -1.0f}}, tri).value_or(-1.0f) ==
          doctest::Approx(3.0f));
    CHECK_FALSE(IntersectRayTriangle(Ray{Vec3{2.0f, 2.0f, 3.0f}, Vec3{0.0f, 0.0f, -1.0f}}, tri).has_value());

    int fail_runs = 0;
    int ok_runs = 0;
    int closed = -1;
    int destroyed = 0;
    try {
        auto f = raii::MakeScopeFail([&] { ++fail_runs; });
        auto s = raii::MakeScopeSuccess([&] { ++ok_runs; });
        CHECK((f.Active() && s.Active()));
        throw std::runtime_error("scope failure");
    } catch (const std::runtime_error& error) {
        CHECK(StrView{error.what()} == "scope failure");
    }
    CHECK((fail_runs == 1 && ok_runs == 0));
    {
        auto r = raii::MakeUniqueResource(42, [&](int h) { closed = h; });
        auto m = std::move(r);
        CHECK((!r.Active() && m.Get() == 42)); // NOLINT(bugprone-use-after-move)
    }
    CHECK(closed == 42);
    int sv = 1;
    {
        raii::ScopedValue guard{sv, 9};
        CHECK((sv == 9 && guard.Saved() == 1));
        guard.Release();
    }
    CHECK(sv == 9);
    struct Tracked {
        int v;
        int* d;
        ~Tracked() { ++(*d); }
    };
    {
        auto box = MakeHeapBox<Tracked>(123, &destroyed);
        auto mv = std::move(box);
        CHECK((box == nullptr && mv->v == 123));
    }
    CHECK(destroyed == 1);
}

TEST_CASE("foundation_base_record: framing, errors, and empty payloads") {
    static_assert(kRecordHeaderSize == 20u);
    constexpr u32 kTagA = 0x54533342u;
    constexpr u32 kVer = 1u;
    const RecordContract c{kTagA, kVer};
    const std::string body(215u, '\x5A');
    std::vector<byte> framed;
    AppendRecord(framed, c, std::as_bytes(std::span{body}));
    const auto dec = ReadRecord(framed, c);
    REQUIRE(dec);
    CHECK(std::ranges::equal(*dec, std::as_bytes(std::span{body})));

    CHECK(ReadRecord(std::span<const byte>{framed}.first(kRecordHeaderSize - 1u), c) ==
          std::unexpected(RecordError::Truncated));
    auto bad = framed;
    bad[0] = byte{0};
    bad[4] = byte{2};
    bad[8] = byte{0};
    bad[16] ^= byte{1};
    CHECK(ReadRecord(bad, c) == std::unexpected(RecordError::BadTag));
    bad[0] = framed[0];
    CHECK(ReadRecord(bad, c) == std::unexpected(RecordError::UnsupportedVersion));
    bad[4] = framed[4];
    CHECK(ReadRecord(bad, c) == std::unexpected(RecordError::SizeMismatch));
    bad[8] = framed[8];
    CHECK(ReadRecord(bad, c) == std::unexpected(RecordError::ChecksumMismatch));
    CHECK(ReadRecord(std::span<const byte>{framed}.first(framed.size() - 1u), c) ==
          std::unexpected(RecordError::SizeMismatch));
}

TEST_CASE("types_strings: SmallStr, ASCII, and multithreaded StringInterner with collisions") {
    const f32 nf = std::numeric_limits<f32>::quiet_NaN();
    CHECK((!NearZero(nf) && !NearlyEqual(nf, nf)));

    SmallStr<16> sm{"alpha"};
    CHECK((sm.capacity() == 16u && sm.Append("_beta") && sm == "alpha_beta" && !sm.Append("_overflow_too_long") &&
           sm == "alpha_beta"));
    static_assert(TrimAscii(" \t\r\nhello \f\v ") == "hello" && EqualsIgnoreCaseAscii("EngineCore", "enginecore"));

    CHECK(ParseIntegerExact<u16>("65535") == std::numeric_limits<u16>::max());
    CHECK(ParseIntegerExact<i32>("-42") == -42);
    CHECK((ParseIntegerExact<u32, 16>("fE") == 254u));
    for (const StrView input : {"", "65536", "18x", "-1", "+2", " 3", "7 "}) {
        CHECK_FALSE(ParseIntegerExact<u16>(input).has_value());
    }

    StringInterner interner{usize{4} * 1024 * 1024};
    constexpr usize kThreads = 4u;
    constexpr usize kPer = 100u;
    std::vector<std::string> shared;
    shared.reserve(kPer);
    for (usize i = 0u; i < kPer; ++i) shared.push_back("shared_asset_" + std::to_string(i));
    std::atomic<bool> failed{false};
    {
        std::vector<std::jthread> ths;
        ths.reserve(kThreads);
        for (usize t = 0u; t < kThreads; ++t) {
            ths.emplace_back([&, t] {
                for (usize i = 0u; i < kPer; ++i) {
                    const StrID id = interner.Intern(shared[i]);
                    const std::string uk = "t_" + std::to_string(t) + "_" + std::to_string(i);
                    if (id != StrID{shared[i]} || interner.Resolve(id).View() != shared[i] ||
                        interner.Resolve(interner.Intern(uk)).View() != uk) {
                        failed.store(true, std::memory_order_relaxed);
                        return;
                    }
                }
            });
        }
    }
    CHECK((!failed.load() && interner.Count() == kPer + kThreads * kPer));

    // Hash collision & zero-hash resistance.
    const StrView z0("\xd5\x6b\xb9\x53\x42\x87\x08\x36", 8u);
    const StrView s1("\xd5\x6b\xb9\x53\x42\x87\x08\x36"
                     "A",
                     9u);
    const StrView s2("\xd5\x6b\xb9\x53\x42\x87\x08\x36\x00"
                     "A",
                     10u);
    REQUIRE((HashStr64(z0) == 0u && HashStr64(s1) == HashStr64(s2)));
    StringInterner col{usize{1} * 1024 * 1024};
    const StrID id0 = col.Intern(z0);
    const StrID id1 = col.Intern(s1);
    const StrID id2 = col.Intern(s2);
    CHECK((!id0.empty() && id1 != id2 && col.Resolve(id0).View() == z0 && col.Resolve(id1).View() == s1 &&
           col.Resolve(id2).View() == s2 && col.Intern(s2) == id2 && col.Count() == 3u));
}

} // namespace
