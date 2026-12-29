#include <engine/core/achievements.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/checked.hpp>
#include <engine/core/core.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/math.hpp>
#include <engine/core/math/primitives.hpp>
#include <engine/core/memory/heap_box.hpp>
#include <engine/core/raii/raii.hpp>
#include <engine/core/record.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <doctest/doctest.h>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <vector>

namespace {

using namespace core;
using namespace core::literals;

template <class To>
concept castable = requires { CheckedCast<To>(1); };
template <class T>
concept addable = requires(T v) { CheckedAdd(v, v); };
template <class T>
concept multipliable = requires(T v) { CheckedMul(v, v); };
template <class T>
concept saturatable = requires(T v) {
    SaturatingAdd(v, v);
    SaturatingSub(v, v);
    SaturatingMul(v, v);
};

u64 RefFnv1aChecksum(u64 num, std::string_view text) {
    u64 v = 14695981039346656037ULL;
    auto feed_u64 = [&](u64 n) {
        for (int i = 0; i < 8; ++i, n >>= 8) {
            v = (v ^ static_cast<u8>(n)) * 1099511628211ULL;
        }
    };
    feed_u64(num);
    feed_u64(text.size());
    for (char c : text) v = (v ^ static_cast<u8>(c)) * 1099511628211ULL;
    return v;
}

i32 AddFree(i32 a, i32 b) {
    return a + b;
}
void AccumulateVoid(i32& total, i32 delta) {
    total += delta;
}
i32 ApplyBinary(FnView<i32(i32, i32)> fn, i32 a, i32 b) {
    return fn ? fn(a, b) : -1;
}

TEST_CASE("primitives: checked arithmetic, bytes, reader, hash, scalar types, and Handle") {
    static_assert(castable<signed char> && castable<unsigned short> && castable<i64>);
    static_assert(!castable<char> && !castable<bool> && !castable<char8_t> && !castable<wchar_t>);
    static_assert(addable<u16> && !addable<bool> && !addable<char16_t> && !addable<int>);
    static_assert(multipliable<u32> && !multipliable<i32> && !multipliable<bool> && !multipliable<char>);
    static_assert(saturatable<i64> && saturatable<u64> && !saturatable<bool> && !saturatable<char>);

    constexpr auto kU32Max = std::numeric_limits<u32>::max();
    constexpr auto kI64Max = std::numeric_limits<i64>::max();
    constexpr auto kI64Min = std::numeric_limits<i64>::min();
    constexpr auto kU64Max = std::numeric_limits<u64>::max();
    static_assert(CheckedAdd<u32>(kU32Max - 1u, 1u) == kU32Max && !CheckedAdd<u32>(kU32Max, 1u));
    static_assert(CheckedMul<u32>(0u, kU32Max) == 0u && CheckedMul<u32>(kU32Max, 1u) == kU32Max &&
                  !CheckedMul<u32>(kU32Max, 2u));
    static_assert(SaturatingAdd<i64>(kI64Max, 1) == kI64Max && SaturatingAdd<i64>(kI64Max, kI64Max) == kI64Max);
    static_assert(SaturatingAdd<i64>(kI64Min, -1) == kI64Min && SaturatingAdd<i64>(kI64Min, kI64Min) == kI64Min);
    static_assert(SaturatingAdd<u64>(kU64Max, 1u) == kU64Max && SaturatingSub<u64>(0u, 1u) == 0u);
    static_assert(SaturatingSub<i64>(kI64Min, 1) == kI64Min && SaturatingSub<i64>(kI64Max, -1) == kI64Max);
    static_assert(SaturatingSub<i64>(kI64Min, kI64Max) == kI64Min && SaturatingSub<i64>(kI64Max, kI64Min) == kI64Max);
    static_assert(SaturatingMul<i64>(kI64Min, -1) == kI64Max && SaturatingMul<i64>(kI64Min, kI64Min) == kI64Max);
    static_assert(SaturatingMul<i64>(kI64Max, -2) == kI64Min && SaturatingMul<i64>(kI64Max, 2) == kI64Max &&
                  SaturatingMul<u64>(kU64Max, 2u) == kU64Max);

    CHECK((CheckedCast<signed char>(-128) == static_cast<signed char>(-128) && !CheckedCast<unsigned char>(256)));
    CHECK((!CheckedAdd<u64>(kU64Max, 1u) && CheckedMul<u64>(u64{1} << 32, u64{1} << 31) == (u64{1} << 63) &&
           !CheckedMul<u64>(u64{1} << 32, u64{1} << 32)));
    CHECK((CheckedAlignUp<u64>(0u, 2048u) == 0u && CheckedAlignUp<u64>(1u, 2048u) == 2048u &&
           CheckedAlignUp<u64>(2048u, 2048u) == 2048u && CheckedAlignUp<u32>(10u, 3u) == 12u &&
           !CheckedAlignUp<u32>(kU32Max - 2046u, 2048u) &&
           CheckedAlignUp<u32>(kU32Max - 2047u, 2048u) == kU32Max - 2047u && !CheckedAlignUp<u32>(5u, 0u)));
    CHECK((CheckedCast<u32>(u64{kU32Max}) == kU32Max && !CheckedCast<u32>(u64{kU32Max} + 1u) && !CheckedCast<u32>(-1) &&
           CheckedCast<i8>(-128) == i8{-128} && !CheckedCast<i8>(128)));

    // Bytes & ByteReader.
    constexpr std::array<u8, 9> kRaw{0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99};
    static_assert(LoadLe<u16>(kRaw.data()) == 0x2211u && LoadBe<u16>(kRaw.data()) == 0x1122u &&
                  LoadLe<u32>(kRaw.data()) == 0x44332211u && LoadLe<u64>(kRaw.data()) == 0x8877665544332211ULL &&
                  LoadBe<u32>(kRaw.data()) == 0x11223344u);
    const std::span<const u8> v(kRaw);
    CHECK((ReadLe<u32>(v, 1u) == 0x55443322u && ReadLe<u32>(v, 3u) == 0x77665544u &&
           ReadLe<u64>(v, 1u) == 0x9988776655443322ULL && ReadLe<u32>(v, 5u) == 0x99887766u && !ReadLe<u32>(v, 6u) &&
           !ReadLe<u8>(v, 9u) && !ReadLe<u8>(v, std::numeric_limits<usize>::max()) &&
           !ReadLe<u16>(std::span<const u8>{}, 0u) && !ReadBe<u64>(v, 2u)));
    const std::array<byte, 4> as_b{byte{0xfe}, byte{0xff}, byte{0x00}, byte{0x80}};
    CHECK((ReadLe<u32>(std::span{as_b}, 0u) == 0x8000fffeu &&
           ReadLe<u32>(std::span{std::string_view("\xfe\xff\x00\x80", 4u)}, 0u) == 0x8000fffeu));
    std::array<byte, 6> out{};
    CHECK((WriteLe<u32>(std::span{out}, 1u, 0xa1b2c3d4u) && out[0] == byte{0} && out[1] == byte{0xd4} &&
           out[4] == byte{0xa1} && out[5] == byte{0} && !WriteLe<u32>(std::span{out}, 3u, 0xffffffffu) &&
           out[3] == byte{0xb2} && out[5] == byte{0}));
    std::vector<u8> app;
    AppendLe<u16>(app, 0xbeefu);
    AppendLe<u32>(app, 0x01020304u);
    CHECK(app == std::vector<u8>{0xef, 0xbe, 0x04, 0x03, 0x02, 0x01});

    ByteReader r{std::span<const u8>{kRaw}.first(7u)};
    CHECK((r.Le<u16>() == 0x2211u && r.Be<u32>() == 0x33445566u && r.Position() == 6u && r.Remaining() == 1u &&
           !r.Le<u16>() && !r.Take(2u) && r.Position() == 6u));
    const auto tail = r.Take(1u);
    CHECK((tail && tail->size() == 1u && (*tail)[0] == byte{0x77} && r.Remaining() == 0u));

    // FNV-1a & CRC32 differential check.
    static_assert(Fnv1a64(std::span<const char>{}) == 0xcbf29ce484222325ULL);
    static_assert(Crc32Str("") == 0u && Crc32Str("123456789") == 0xCBF43926u &&
                  Crc32Str("The quick brown fox jumps over the lazy dog") == 0x414FA339u);
    CHECK((Fnv1a64(std::span{std::string_view("a")}) == 0xaf63dc4c8601ec8cULL &&
           Fnv1a64(std::span{std::string_view("foobar")}) == 0x85944171f73967e8ULL));
    CHECK(Fnv1a64Update(Fnv1a64(std::span{std::string_view("foo")}), std::span{std::string_view("bar")}) ==
          Fnv1a64(std::span{std::string_view("foobar")}));
    const std::array<i16, 3> words{0x1234, -1, 0};
    const std::array<u8, 6> le_b{0x34, 0x12, 0xff, 0xff, 0x00, 0x00};
    CHECK(Fnv1a64Le16(std::span<const i16>{words}) == Fnv1a64(std::span{le_b}));
    for (const std::string_view txt : {std::string_view{}, std::string_view("Hero"), std::string_view("\0\xff", 2u)}) {
        std::array<u8, 8> w{};
        StoreLe(w.data(), u64{7});
        auto h = Fnv1a64Update(kFnv1a64OffsetBasis, std::span<const u8>{w});
        StoreLe(w.data(), static_cast<u64>(txt.size()));
        h = Fnv1a64Update(Fnv1a64Update(h, std::span<const u8>{w}), std::span{txt});
        CHECK(h == RefFnv1aChecksum(7u, txt));
    }
    CHECK(Crc32Update(Crc32(std::span{std::string_view("1234")}), std::span{std::string_view("56789")}) == 0xCBF43926u);
    auto ref_crc = [](std::span<const u8> d) noexcept -> u32 {
        u32 c = 0xFFFFFFFFu;
        for (u8 b : d) {
            c ^= b;
            for (u32 bit = 0u; bit < 8u; ++bit) c = (c & 1u) ? ((c >> 1u) ^ 0xEDB88320u) : (c >> 1u);
        }
        return ~c;
    };
    std::vector<u8> pay(257u);
    for (usize i = 0u; i < pay.size(); ++i) pay[i] = static_cast<u8>((i * 73u + 19u) & 0xFFu);
    for (usize len = 0u; len <= 64u; ++len) {
        const auto sl = std::span<const u8>{pay.data() + (len & 7u), len};
        CHECK(Crc32(sl) == ref_crc(sl));
    }
    const u32 exp_crc = ref_crc(pay);
    u32 streamed = 0u;
    for (usize off = 0u; off < pay.size(); off += 13u)
        streamed = Crc32Update(streamed, std::span<const u8>{pay}.subspan(off, std::min<usize>(13u, pay.size() - off)));
    CHECK((Crc32(std::span<const u8>{pay}) == exp_crc && streamed == exp_crc));

    // Scalar sizes & Handle.
    static_assert(sizeof(u8) == 1 && sizeof(i8) == 1 && sizeof(u16) == 2 && sizeof(i16) == 2 && sizeof(u32) == 4 &&
                  sizeof(i32) == 4 && sizeof(u64) == 8 && sizeof(i64) == 8 && sizeof(f32) == 4 && sizeof(f64) == 8 &&
                  sizeof(usize) == sizeof(void*) && sizeof(isize) == sizeof(void*) && sizeof(uptr) == sizeof(void*) &&
                  sizeof(iptr) == sizeof(void*) && sizeof(b8) == 1 && sizeof(b32) == 4 && sizeof(byte) == 1 &&
                  sizeof(c8) == 1 && sizeof(c32) == 4);
    struct EntityTag {};
    using EH = Handle<EntityTag>;
    static_assert(sizeof(EH) == 8 && std::is_trivially_copyable_v<EH>);
    constexpr EH kInv{};
    constexpr EH kH1{42u, 7u};
    constexpr EH kH2{42u, 8u};
    constexpr EH kH3{43u, 7u};
    constexpr EH kMax{0xFFFF'FFFFu, 0xFFFF'FFFFu};
    static_assert(!kInv.Valid() && !static_cast<bool>(kInv) && kInv.Packed() == 0u && kH1.Valid() &&
                  static_cast<bool>(kH1));
    static_assert(kH1.Packed() == ((u64{7} << 32) | 42u) && EH::Unpack(kH1.Packed()) == kH1 &&
                  EH::Unpack(kMax.Packed()) == kMax && kH1 < kH3 && kH1 < kH2 && kH1 != kH2);
}

TEST_CASE("core: AchievementRegistry, FnView, geometry primitives, RAII, and HeapBox") {
    // AchievementRegistry.
    AchievementRegistry reg{};
    const StrID id_a("ach.first");
    const StrID id_b("ach.ten");
    const StrID id_max("ach.max");
    CHECK(reg.Register({.id = id_a, .title = "First", .description = "First unlock", .target_progress = 1}));
    CHECK_FALSE(reg.Register({.id = id_a, .title = "Dup", .description = "Dup", .target_progress = 1}));
    CHECK(reg.Register({.id = id_b, .title = "Ten", .description = "Reach 10", .target_progress = 10}));
    CHECK(
        (reg.TotalCount() == 2u && reg.UnlockedCount() == 0u && !reg.Increment(id_b, 4, 10u) && !reg.IsUnlocked(id_b)));
    CHECK((reg.Increment(id_b, 6, 20u) && reg.IsUnlocked(id_b) && reg.Unlock(id_a, 30u) && reg.UnlockedCount() == 2u));
    std::vector<StrID> drained;
    reg.DrainNewlyUnlocked(drained);
    CHECK((drained.size() == 2u && !reg.HasPendingUnlocks()));
    const auto snap = reg.CaptureState();
    reg.ResetProgress();
    CHECK(reg.UnlockedCount() == 0u);
    reg.RestoreState(snap);
    CHECK((reg.UnlockedCount() == 2u && reg.IsUnlocked(id_a) && reg.IsUnlocked(id_b)));

    constexpr i64 kI64Max = std::numeric_limits<i64>::max();
    CHECK(reg.Register({.id = id_max, .title = "Max", .description = "Boundary", .target_progress = kI64Max}));
    CHECK((!reg.Increment(id_max, kI64Max - 5, 40u) && reg.Increment(id_max, kI64Max, 50u)));
    CHECK((reg.Progress(id_max)->current == kI64Max && reg.Progress(id_max)->unlocked));

    // FnView.
    static_assert(std::is_trivially_copyable_v<FnView<i32(i32, i32)>> && sizeof(FnView<void()>) == sizeof(void*) * 2u);
    i32 (*null_fn)(i32, i32) = nullptr;
    CHECK((!FnView<i32(i32, i32)>{} && FnView<i32(i32, i32)>{nullptr} == nullptr && !FnView<i32(i32, i32)>{null_fn} &&
           ApplyBinary({}, 2, 3) == -1));
    CHECK((FnView<i32(i32, i32)>{&AddFree}(4, 9) == 13 && ApplyBinary(&AddFree, 10, 5) == 15));
    i32 bias = 7;
    i32 running = 0;
    i32 void_total = 10;
    CHECK(ApplyBinary([bias](i32 a, i32 b) { return a * b + bias; }, 3, 4) == 19);
    auto mut = [&running](i32 step) mutable { running += step; };
    const FnView<void(i32)> mut_v{mut};
    mut_v(5);
    mut_v(8);
    CHECK(running == 13);
    struct Mult {
        i32 f = 3;
        i32 operator()(i32 v) const { return v * f; }
    };
    const Mult mult{6};
    CHECK(FnView<i32(i32)>{mult}(7) == 42);
    FnView<void(i32&, i32)>{&AccumulateVoid}(void_total, 15);
    CHECK(void_total == 25);

    // Geometry primitives & ray intersections.
    constexpr Segment2D kS2{{0.0f, 0.0f}, {10.0f, 0.0f}};
    constexpr Segment3D kS3{{0.0f, 0.0f, 0.0f}, {0.0f, 3.0f, 4.0f}};
    constexpr Triangle2D kT2{{0.0f, 0.0f}, {4.0f, 0.0f}, {0.0f, 3.0f}};
    constexpr Quad2D kQ2{{{{0.0f, 0.0f}, {2.0f, 0.0f}, {2.0f, 2.0f}, {0.0f, 2.0f}}}};
    static_assert(kS2.LengthSq() == 100.0f && kS2.at(0.25f) == Vec2{2.5f, 0.0f} &&
                  kS2.ClosestPoint(Vec2{4.0f, 5.0f}) == Vec2{4.0f, 0.0f} &&
                  kS2.ClosestPoint(Vec2{-3.0f, 2.0f}) == Vec2{0.0f, 0.0f} && kS3.LengthSq() == 25.0f &&
                  kS3.ClosestPoint(Vec3{2.0f, 6.0f, 8.0f}) == Vec3{0.0f, 3.0f, 4.0f} && kT2.Area() == 6.0f &&
                  kQ2.ToTriangles(QuadOrder::LoopCCW)[0].Area() == 2.0f);
    CHECK((kS2.Length() == doctest::Approx(10.0f) && kS3.Length() == doctest::Approx(5.0f) &&
           kT2.Centroid().x == doctest::Approx(4.0f / 3.0f) && kT2.Centroid().y == doctest::Approx(1.0f)));
    const Triangle3D t3{{0.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}, {0.0f, 2.0f, 0.0f}};
    CHECK((t3.Area() == doctest::Approx(2.0f) && t3.Normal() == Vec3{0.0f, 0.0f, 1.0f}));
    const auto q3t =
        Quad3D{{{{0.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}, {2.0f, 2.0f, 0.0f}, {0.0f, 2.0f, 0.0f}}}}.ToTriangles(
            QuadOrder::Strip);
    CHECK((q3t[0].Area() == doctest::Approx(2.0f) && q3t[1].Area() == doctest::Approx(2.0f)));
    std::array<u32, 6> idx{};
    CHECK((FillQuadIndices<u32>(idx, 1u, 0u, QuadOrder::LoopCCW) == 6u &&
           idx == std::array<u32, 6>{0u, 1u, 2u, 0u, 2u, 3u} && FullscreenTriangle().size() == 3u));

    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    const Plane fl{Vec3{0.0f, 1.0f, 0.0f}, 0.0f};
    const Triangle3D tri{Vec3{-1.0f, -1.0f, 0.0f}, Vec3{1.0f, -1.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}};
    CHECK(IntersectRayBounds(Ray{Vec3{0.0f, 0.0f, 5.0f}, Vec3{0.0f, 0.0f, -1.0f}}, Bounds{Vec3{-1.0f}, Vec3{1.0f}})
              .value_or(-1.0f) == doctest::Approx(4.0f));
    CHECK(IntersectRayPlane(Ray{Vec3{0.0f, 5.0f, 0.0f}, Vec3{0.0f, -1.0f, 0.0f}}, fl).value_or(-1.0f) ==
          doctest::Approx(5.0f));
    CHECK_FALSE(IntersectRayPlane(Ray{Vec3{0.0f, 5.0f, 0.0f}, Vec3{1.0f, 0.0f, 0.0f}}, fl).has_value());
    CHECK_FALSE(IntersectRayPlane(Ray{Vec3{0.0f, 5.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}}, fl).has_value());
    CHECK_FALSE(IntersectRayPlane(Ray{Vec3{nan, 5.0f, 0.0f}, Vec3{0.0f, -1.0f, 0.0f}}, fl).has_value());
    CHECK(IntersectRayTriangle(Ray{Vec3{0.0f, 0.0f, 3.0f}, Vec3{0.0f, 0.0f, -1.0f}}, tri).value_or(-1.0f) ==
          doctest::Approx(3.0f));
    CHECK(IntersectRayTriangle(Ray{Vec3{0.0f, 0.0f, -4.0f}, Vec3{0.0f, 0.0f, 1.0f}}, tri).value_or(-1.0f) ==
          doctest::Approx(4.0f));
    for (const Ray miss :
         {Ray{Vec3{2.0f, 2.0f, 3.0f}, Vec3{0.0f, 0.0f, -1.0f}}, Ray{Vec3{0.0f, 0.0f, 3.0f}, Vec3{1.0f, 0.0f, 0.0f}},
          Ray{Vec3{0.0f, 0.0f, -3.0f}, Vec3{0.0f, 0.0f, -1.0f}}}) {
        CHECK_FALSE(IntersectRayTriangle(miss, tri).has_value());
    }

    // RAII & HeapBox.
    int count = 0;
    int fail_runs = 0;
    int ok_runs = 0;
    int closed = -1;
    int inv_closed = 0;
    int rel_closed = 0;
    int mode = 10;
    int destroyed = 0;
    {
        auto g = raii::MakeScopeExit([&] { ++count; });
        CHECK(g.Active());
    }
    {
        auto g = raii::MakeScopeExit([&] { ++count; });
        g.Release();
        CHECK_FALSE(g.Active());
    }
    {
        auto g1 = raii::MakeScopeExit([&] { ++count; });
        auto g2 = std::move(g1);
        CHECK((!g1.Active() && g2.Active())); // NOLINT(bugprone-use-after-move)
    }
    CHECK(count == 2);
    {
        auto f = raii::MakeScopeFail([&] { ++fail_runs; });
        auto s = raii::MakeScopeSuccess([&] { ++ok_runs; });
        CHECK((f.Active() && s.Active()));
    }
    CHECK((fail_runs == 0 && ok_runs == 1));
    bool caught = false;
    try {
        auto f = raii::MakeScopeFail([&] { ++fail_runs; });
        auto s = raii::MakeScopeSuccess([&] { ++ok_runs; });
        CHECK((f.Active() && s.Active()));
        throw std::runtime_error("x");
    } catch (const std::runtime_error&) {
        caught = true;
    }
    CHECK((caught && fail_runs == 1 && ok_runs == 1));
    {
        auto r = raii::MakeUniqueResource(42, [&](int h) { closed = h; });
        auto m = std::move(r);
        CHECK((!r.Active() && m.Get() == 42)); // NOLINT(bugprone-use-after-move)
    }
    {
        auto inv = raii::MakeUniqueResourceChecked(-1, -1, [&](int) { ++inv_closed; });
        CHECK_FALSE(inv.Active());
    }
    int taken = 0;
    {
        auto r = raii::MakeUniqueResource(77, [&](int) { ++rel_closed; });
        taken = r.Release();
        CHECK_FALSE(r.Active());
    }
    CHECK((closed == 42 && inv_closed == 0 && rel_closed == 0 && taken == 77));
    {
        raii::ScopedValue sv{mode, 25};
        CHECK((mode == 25 && sv.Saved() == 10));
    }
    CHECK(mode == 10);
    {
        raii::ScopedValue sv{mode, 99};
        sv.Release();
    }
    CHECK(mode == 99);
    usize depth = 0u;
    {
        raii::ScopedCounter c1{depth};
        CHECK(depth == 1u);
        {
            raii::ScopedCounter c2{depth};
            CHECK(depth == 2u);
        }
        CHECK(depth == 1u);
    }
    CHECK(depth == 0u);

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
    struct Throwing {
        explicit Throwing(bool t) {
            if (t) throw std::runtime_error("fail");
        }
    };
    CHECK_THROWS_AS((void)MakeHeapBox<Throwing>(true), std::runtime_error);
}

TEST_CASE("foundation_base_record: framing, errors, and empty payloads") {
    static_assert(kRecordHeaderSize == 20u);
    constexpr u32 kTagA = 0x54533342u;
    constexpr u32 kTagB = 0x53503342u;
    constexpr u32 kVer = 1u;
    // Compact staged regression payloads (verified byte-for-byte with AppendRecord/ReadRecord).
    const auto check_roundtrip = [](u32 tag, std::string_view body) {
        const RecordContract c{tag, kVer};
        std::vector<byte> framed;
        AppendRecord(framed, c, std::as_bytes(std::span{body}));
        CHECK((LoadLe<u32>(framed.data()) == tag && LoadLe<u32>(framed.data() + 4u) == kVer &&
               LoadLe<u64>(framed.data() + 8u) == body.size()));
        const auto dec = ReadRecord(framed, c);
        REQUIRE(dec);
        CHECK(std::ranges::equal(*dec, std::as_bytes(std::span{body})));
        return framed;
    };
    const auto framed_a = check_roundtrip(kTagA, std::string(215u, '\x5A'));
    (void)check_roundtrip(kTagB, std::string(240u, '\xA5'));

    const RecordContract c{kTagA, kVer};
    for (usize sz = 0u; sz < kRecordHeaderSize; ++sz)
        CHECK(ReadRecord(std::span<const byte>{framed_a}.first(sz), c) == std::unexpected(RecordError::Truncated));

    auto bad = framed_a;
    bad[0] = byte{0};
    bad[4] = byte{2};
    bad[8] = byte{0};
    bad[16] ^= byte{1};
    CHECK(ReadRecord(bad, c) == std::unexpected(RecordError::BadTag));
    bad[0] = framed_a[0];
    CHECK(ReadRecord(bad, c) == std::unexpected(RecordError::UnsupportedVersion));
    bad[4] = framed_a[4];
    CHECK(ReadRecord(bad, c) == std::unexpected(RecordError::SizeMismatch));
    bad[8] = framed_a[8];
    CHECK(ReadRecord(bad, c) == std::unexpected(RecordError::ChecksumMismatch));
    CHECK(ReadRecord(std::span<const byte>{framed_a}.first(framed_a.size() - 1u), c) ==
          std::unexpected(RecordError::SizeMismatch));
    auto extra = framed_a;
    extra.push_back(byte{0});
    CHECK(ReadRecord(extra, c) == std::unexpected(RecordError::SizeMismatch));

    std::vector<byte> out{byte{0xaa}};
    AppendRecord(out, {kTagB, kVer}, {});
    const std::span<const byte> empty_rec(out.data() + 1u, out.size() - 1u);
    CHECK((empty_rec.size() == kRecordHeaderSize && ReadRecord(empty_rec, {kTagB, kVer})->empty() &&
           LoadLe<u64>(empty_rec.data() + 8u) == 0u && LoadLe<u32>(empty_rec.data() + 16u) == 0u));
}

TEST_CASE("types_strings: epsilon, StrID/TextID, ZStrView/SmallStr, ASCII, and StringInterner") {
    static_assert(kEpsilon<f32> == 1e-5f && kEpsilon<f64> == 1e-9);
    static_assert(NearZero(0.0f) && NearZero(1e-6f) && NearZero(-1e-6f) && NearZero(kEpsilon<f32>) &&
                  !NearZero(2e-5f) && NearZero(0.005f, 0.01f) && !NearZero(0.02f, 0.01f) && NearZero(1e-10) &&
                  !NearZero(1e-8));
    static_assert(NearlyEqual(1.0f, 1.0f + 5e-6f) && !NearlyEqual(1.0f, 1.0f + 5e-5f) &&
                  NearlyEqual(1.0, 1.0 + 5e-10) && !NearlyEqual(1.0, 1.0 + 5e-9) && NearlyEqual(10.0f, 10.5f, 0.5f) &&
                  !NearlyEqual(10.0f, 10.6f, 0.5f));
    const f32 nf = std::numeric_limits<f32>::quiet_NaN();
    const f64 nd = std::numeric_limits<f64>::quiet_NaN();
    CHECK((!NearZero(nf) && !NearZero(nd) && !NearlyEqual(nf, nf) && !NearlyEqual(nf, 0.0f) && !NearlyEqual(nd, nd) &&
           !NearlyEqual(0.0, nd)));

    constexpr StrID kEmpty{};
    constexpr StrID kA = "player_spawn"_id;
    constexpr StrID kB = StrID{"player_spawn"};
    constexpr StrID kC = "enemy_spawn"_id;
    static_assert(kEmpty.empty() && !static_cast<bool>(kEmpty) && kA == kB && kA != kC && !kA.empty() &&
                  kA.hash == HashStr64("player_spawn") && StrID{StrView{""}}.empty());
    constexpr TextID kInvT{};
    constexpr TextID kValT{42u};
    static_assert(!kInvT.Valid() && kValT.Valid() && kInvT < kValT);

    constexpr ZStrView kLit{"hello"};
    static_assert(kLit.size() == 5u && !kLit.empty() && kLit.CStr()[5] == '\0');
    const Str owned = "world";
    const ZStrView from_s{owned};
    const ZStrView from_null{static_cast<cstr>(nullptr)};
    CHECK((std::strcmp(kLit.CStr(), "hello") == 0 && from_s == "world" && from_s.CStr()[5] == '\0' &&
           from_null.empty() && from_null.CStr()[0] == '\0'));

    SmallStr<16> sm{"alpha"};
    CHECK((sm == "alpha" && sm.Zview() == "alpha" && sm.CStr()[5] == '\0' && sm.Append("_beta") && sm == "alpha_beta" &&
           !sm.Append("_overflow_too_long") && sm == "alpha_beta" && sm.Append("123456") &&
           sm.CStr()[sm.capacity()] == '\0' && !sm.Append("!") && sm == "alpha_beta123456"));
    sm.clear();
    CHECK((sm.empty() && sm.CStr()[0] == '\0'));

    static_assert(IsAsciiSpace(' ') && IsAsciiSpace('\t') && IsAsciiSpace('\r') && IsAsciiSpace('\n') &&
                  IsAsciiSpace('\v') && IsAsciiSpace('\f') && !IsAsciiSpace('a') && IsAsciiDigit('0') &&
                  IsAsciiDigit('9') && !IsAsciiDigit('a') && IsAsciiAlpha('a') && IsAsciiAlpha('Z') &&
                  !IsAsciiAlpha('5') && IsAsciiHex('0') && IsAsciiHex('a') && IsAsciiHex('F') && !IsAsciiHex('g') &&
                  ToLowerAscii('A') == 'a' && ToUpperAscii('a') == 'A' &&
                  TrimAscii(" \t\r\nhello world \f\v ") == "hello world" && TrimAscii("   \t\n").empty() &&
                  EqualsIgnoreCaseAscii("EngineCore", "enginecore") && !EqualsIgnoreCaseAscii("EngineCore", "engine"));
    CHECK((ToLowerAscii("HeLLo-123\xC3\xA9") == "hello-123\xC3\xA9" &&
           ToUpperAscii("HeLLo-123\xC3\xA9") == "HELLO-123\xC3\xA9"));

    // Multithreaded StringInterner + hash collision resistance.
    StringInterner interner{usize{4} * 1024 * 1024};
    CHECK((interner.Intern("").empty() && interner.Resolve(StrID{}).empty() &&
           interner.Resolve("unknown_key"_id).empty()));
    constexpr usize kThreads = 8u;
    constexpr usize kPer = 200u;
    std::vector<std::string> shared;
    shared.reserve(kPer);
    for (usize i = 0u; i < kPer; ++i) shared.push_back("shared_asset_key_" + std::to_string(i));
    std::atomic<bool> failed{false};
    {
        std::vector<std::jthread> ths;
        ths.reserve(kThreads);
        for (usize t = 0u; t < kThreads; ++t) {
            ths.emplace_back([&, t] {
                for (usize i = 0u; i < kPer; ++i) {
                    const StrID id = interner.Intern(shared[i]);
                    const ZStrView r = interner.Resolve(id);
                    const std::string uk = "thread_" + std::to_string(t) + "_item_" + std::to_string(i);
                    if (id != StrID{shared[i]} || r.View() != shared[i] || r.CStr()[r.size()] != '\0' ||
                        interner.Resolve(interner.Intern(uk)).View() != uk) {
                        failed.store(true, std::memory_order_relaxed);
                        return;
                    }
                }
            });
        }
    }
    CHECK((!failed.load() && interner.Count() == kPer + kThreads * kPer));
    const StrID gid = GlobalInterner().Intern("engine.core.global_test_key");
    CHECK(GlobalInterner().Resolve(gid) == "engine.core.global_test_key");

    const StrView z0("\xd5\x6b\xb9\x53\x42\x87\x08\x36", 8u);
    const StrView s1("\xd5\x6b\xb9\x53\x42\x87\x08\x36"
                     "A",
                     9u);
    const StrView s2("\xd5\x6b\xb9\x53\x42\x87\x08\x36\x00"
                     "A",
                     10u);
    const StrView s3("\xd5\x6b\xb9\x53\x42\x87\x08\x36\x00\x00"
                     "A",
                     11u);
    REQUIRE((HashStr64(z0) == 0u && HashStr64(s1) != 0u && HashStr64(s1) == HashStr64(s2) &&
             HashStr64(s2) == HashStr64(s3)));
    StringInterner col{usize{1} * 1024 * 1024};
    const StrID id0 = col.Intern(z0);
    const StrID id1 = col.Intern(s1);
    const StrID id2 = col.Intern(s2);
    const StrID id3 = col.Intern(s3);
    CHECK((!id0.empty() && !id1.empty() && !id2.empty() && !id3.empty() && id1 != id2 && id2 != id3 && id1 != id3 &&
           id0 != id1 && col.Resolve(id0).View() == z0 && col.Resolve(id1).View() == s1 &&
           col.Resolve(id2).View() == s2 && col.Resolve(id3).View() == s3 && col.Intern(z0) == id0 &&
           col.Intern(s1) == id1 && col.Intern(s2) == id2 && col.Intern(s3) == id3 && col.Count() == 4u));
}

} // namespace
