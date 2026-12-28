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
#include <cstdint>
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

namespace base_section {

namespace {
using namespace core;
using namespace core;

// Copy of the Reborn campaign checksum (reborn src/game/game.cpp) kept as the differential reference.
class RebornChecksum {
public:
    void Add(u64 number) {
        for (int byte = 0; byte < 8; ++byte) {
            AddByte(static_cast<unsigned char>(number));
            number >>= 8;
        }
    }
    void Add(std::string_view bytes) {
        Add(bytes.size());
        for (const char byte : bytes) AddByte(static_cast<unsigned char>(byte));
    }
    u64 value() const { return m_value; }

private:
    void AddByte(unsigned char byte) {
        m_value ^= byte;
        m_value *= 1099511628211ULL;
    }
    u64 m_value = 14695981039346656037ULL;
};

u64 BaseChecksum(u64 number, std::string_view text) {
    std::array<u8, 8> word{};
    StoreLe(word.data(), number);
    auto hash = Fnv1a64Update(kFnv1a64OffsetBasis, std::span<const u8>(word));
    StoreLe(word.data(), static_cast<u64>(text.size()));
    hash = Fnv1a64Update(hash, std::span<const u8>(word));
    return Fnv1a64Update(hash, std::span(text));
}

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

void TestChecked() {
    static_assert(castable<signed char> && castable<unsigned short> && castable<i64>);
    static_assert(!castable<char> && !castable<bool> && !castable<char8_t> && !castable<wchar_t>);
    static_assert(addable<u16> && !addable<bool> && !addable<char16_t> && !addable<int>);
    static_assert(multipliable<u32> && !multipliable<i32> && !multipliable<bool> && !multipliable<char>);
    static_assert(saturatable<i64> && saturatable<u64> && !saturatable<bool> && !saturatable<char>);
    CHECK((CheckedCast<signed char>(-128) == static_cast<signed char>(-128) && !CheckedCast<unsigned char>(256)));

    constexpr auto kU32Max = std::numeric_limits<u32>::max();
    constexpr auto kI64Max = std::numeric_limits<i64>::max();
    constexpr auto kI64Min = std::numeric_limits<i64>::min();
    constexpr auto kU64Max = std::numeric_limits<u64>::max();
    static_assert(CheckedAdd<u32>(kU32Max - 1, 1) == kU32Max);
    static_assert(!CheckedAdd<u32>(kU32Max, 1));
    CHECK(!CheckedAdd<u64>(kU64Max, 1));

    static_assert(CheckedMul<u32>(0u, kU32Max) == 0u);
    static_assert(CheckedMul<u32>(kU32Max, 1u) == kU32Max);
    static_assert(!CheckedMul<u32>(kU32Max, 2u));
    CHECK(CheckedMul<u64>(u64{1} << 32, u64{1} << 31) == (u64{1} << 63));
    CHECK(!CheckedMul<u64>(u64{1} << 32, u64{1} << 32));

    static_assert(SaturatingAdd<i64>(kI64Max, 1) == kI64Max);
    static_assert(SaturatingAdd<i64>(kI64Max, kI64Max) == kI64Max);
    static_assert(SaturatingAdd<i64>(kI64Min, -1) == kI64Min);
    static_assert(SaturatingAdd<i64>(kI64Min, kI64Min) == kI64Min);
    static_assert(SaturatingAdd<u64>(kU64Max, 1u) == kU64Max);
    static_assert(SaturatingSub<i64>(kI64Min, 1) == kI64Min);
    static_assert(SaturatingSub<i64>(kI64Max, -1) == kI64Max);
    static_assert(SaturatingSub<i64>(kI64Min, kI64Max) == kI64Min);
    static_assert(SaturatingSub<i64>(kI64Max, kI64Min) == kI64Max);
    static_assert(SaturatingSub<u64>(0u, 1u) == 0u);
    static_assert(SaturatingMul<i64>(kI64Min, -1) == kI64Max);
    static_assert(SaturatingMul<i64>(kI64Min, kI64Min) == kI64Max);
    static_assert(SaturatingMul<i64>(kI64Max, -2) == kI64Min);
    static_assert(SaturatingMul<i64>(kI64Max, 2) == kI64Max);
    static_assert(SaturatingMul<u64>(kU64Max, 2u) == kU64Max);

    CHECK(CheckedAlignUp<u64>(0, 2048) == 0u);
    CHECK(CheckedAlignUp<u64>(1, 2048) == 2048u);
    CHECK(CheckedAlignUp<u64>(2048, 2048) == 2048u);
    CHECK(CheckedAlignUp<u32>(10, 3) == 12u);
    CHECK(!CheckedAlignUp<u32>(kU32Max - 2046, 2048));
    CHECK(CheckedAlignUp<u32>(kU32Max - 2047, 2048) == kU32Max - 2047);
    CHECK(!CheckedAlignUp<u32>(5, 0));

    CHECK(CheckedCast<u32>(u64{kU32Max}) == kU32Max);
    CHECK(!CheckedCast<u32>(u64{kU32Max} + 1));
    CHECK(!CheckedCast<u32>(-1));
    CHECK(CheckedCast<i8>(-128) == i8{-128});
    CHECK(!CheckedCast<i8>(128));
}

void TestBytes() {
    constexpr std::array<u8, 9> kRaw{0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88, 0x99};
    static_assert(LoadLe<u16>(kRaw.data()) == 0x2211);
    static_assert(LoadBe<u16>(kRaw.data()) == 0x1122);
    static_assert(LoadLe<u32>(kRaw.data()) == 0x44332211u);
    static_assert(LoadLe<u64>(kRaw.data()) == 0x8877665544332211ULL);
    static_assert(LoadBe<u32>(kRaw.data()) == 0x11223344u);

    // Unaligned offsets read the same bytes as aligned ones.
    const std::span<const u8> view(kRaw);
    CHECK(ReadLe<u32>(view, 1) == 0x55443322u);
    CHECK(ReadLe<u32>(view, 3) == 0x77665544u);
    CHECK(ReadLe<u64>(view, 1) == 0x9988776655443322ULL);

    // Short buffers and offsets past the end, including ones that would wrap size_t.
    CHECK(ReadLe<u32>(view, 5) == 0x99887766u);
    CHECK(!ReadLe<u32>(view, 6));
    CHECK(!ReadLe<u8>(view, 9));
    CHECK(!ReadLe<u8>(view, std::numeric_limits<usize>::max()));
    CHECK(!ReadLe<u16>(std::span<const u8>(), 0));
    CHECK(!ReadBe<u64>(view, 2));

    // std::byte and char views read identically to uint8_t.
    const std::array<std::byte, 4> as_byte{std::byte{0xfe}, std::byte{0xff}, std::byte{0x00}, std::byte{0x80}};
    CHECK(ReadLe<u32>(std::span(as_byte), 0) == 0x8000fffeu);
    const std::string_view text("\xfe\xff\x00\x80", 4);
    CHECK(ReadLe<u32>(std::span(text), 0) == 0x8000fffeu);

    std::array<std::byte, 6> out{};
    CHECK(WriteLe<u32>(std::span(out), 1, 0xa1b2c3d4u));
    CHECK((out[0] == std::byte{0} && out[1] == std::byte{0xd4} && out[4] == std::byte{0xa1} && out[5] == std::byte{0}));
    CHECK(!WriteLe<u32>(std::span(out), 3, 0xffffffffu));
    CHECK((out[3] == std::byte{0xb2} && out[5] == std::byte{0}));

    std::vector<u8> appended;
    AppendLe<u16>(appended, 0xbeef);
    AppendLe<u32>(appended, 0x01020304u);
    CHECK((appended == std::vector<u8>{0xef, 0xbe, 0x04, 0x03, 0x02, 0x01}));
}

void TestReader() {
    const std::array<u8, 7> raw{0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07};
    ByteReader reader{std::span(raw)};
    CHECK(reader.Le<u16>() == 0x0201);
    CHECK(reader.Be<u32>() == 0x03040506u);
    CHECK((reader.Position() == 6 && reader.Remaining() == 1));
    CHECK(!reader.Le<u16>());
    CHECK(reader.Position() == 6);
    CHECK((!reader.Take(2) && reader.Position() == 6));
    const auto tail = reader.Take(1);
    CHECK((tail && tail->size() == 1 && (*tail)[0] == std::byte{0x07} && reader.Remaining() == 0));
}

void TestHash() {
    static_assert(Fnv1a64(std::span<const char>()) == 0xcbf29ce484222325ULL);
    CHECK(Fnv1a64(std::span(std::string_view("a"))) == 0xaf63dc4c8601ec8cULL);
    CHECK(Fnv1a64(std::span(std::string_view("foobar"))) == 0x85944171f73967e8ULL);

    const std::string_view split("foobar");
    const auto head = Fnv1a64(std::span(split.substr(0, 3)));
    CHECK(Fnv1a64Update(head, std::span(split.substr(3))) == Fnv1a64(std::span(split)));

    const std::array<i16, 3> words{0x1234, -1, 0};
    const std::array<u8, 6> le_bytes{0x34, 0x12, 0xff, 0xff, 0x00, 0x00};
    CHECK(Fnv1a64Le16(std::span<const i16>(words)) == Fnv1a64(std::span(le_bytes)));

    for (const std::string_view text : {std::string_view(), std::string_view("Hero"), std::string_view("\0\xff", 2)}) {
        RebornChecksum reference;
        reference.Add(7);
        reference.Add(text);
        CHECK(BaseChecksum(7, text) == reference.value());
    }

    static_assert(Crc32Str("") == 0x00000000u);
    static_assert(Crc32Str("123456789") == 0xCBF43926u);
    static_assert(Crc32Str("The quick brown fox jumps over the lazy dog") == 0x414FA339u);
    const std::string_view vec("123456789");
    const auto crc_part = Crc32(std::span(vec.substr(0, 4)));
    CHECK(Crc32Update(crc_part, std::span(vec.substr(4))) == 0xCBF43926u);

    // Differential check of slicing-by-8 Crc32 across lengths 0..64, unaligned slices, and chunked updates.
    auto ref_crc32 = [](std::span<const u8> data) noexcept -> u32 {
        u32 crc = 0xFFFFFFFFu;
        for (const u8 b : data) {
            crc ^= b;
            for (u32 bit = 0u; bit < 8u; ++bit) {
                crc = (crc & 1u) != 0u ? ((crc >> 1u) ^ 0xEDB88320u) : (crc >> 1u);
            }
        }
        return ~crc;
    };
    std::vector<u8> payload(257u);
    for (usize i = 0u; i < payload.size(); ++i) payload[i] = static_cast<u8>((i * 73u + 19u) & 0xFFu);
    for (usize len = 0u; len <= 64u; ++len) {
        const auto slice = std::span<const u8>(payload.data() + (len & 7u), len);
        CHECK(Crc32(slice) == ref_crc32(slice));
    }
    const auto full = std::span<const u8>(payload);
    const u32 expected_full = ref_crc32(full);
    CHECK(Crc32(full) == expected_full);
    u32 streamed = 0u;
    for (usize off = 0u; off < payload.size();) {
        const usize step = std::min<usize>(payload.size() - off, 13u);
        streamed = Crc32Update(streamed, full.subspan(off, step));
        off += step;
    }
    CHECK(streamed == expected_full);
}

void TestScalarTypeSizes() {
    static_assert(sizeof(u8) == 1 && sizeof(i8) == 1);
    static_assert(sizeof(u16) == 2 && sizeof(i16) == 2);
    static_assert(sizeof(u32) == 4 && sizeof(i32) == 4);
    static_assert(sizeof(u64) == 8 && sizeof(i64) == 8);
    static_assert(sizeof(f32) == 4 && sizeof(f64) == 8);
    static_assert(sizeof(usize) == sizeof(void*) && sizeof(isize) == sizeof(void*));
    static_assert(sizeof(uptr) == sizeof(void*) && sizeof(iptr) == sizeof(void*));
    static_assert(sizeof(b8) == 1 && sizeof(b32) == 4);
    static_assert(sizeof(byte) == 1 && sizeof(c8) == 1 && sizeof(c32) == 4);
}

void TestHandleTypes() {
    struct EntityTag {};
    using EntityHandle = Handle<EntityTag>;
    static_assert(sizeof(EntityHandle) == 8);
    static_assert(std::is_trivially_copyable_v<EntityHandle>);

    constexpr EntityHandle kInvalid{};
    static_assert(!kInvalid.Valid());
    static_assert(!static_cast<bool>(kInvalid));
    static_assert(kInvalid.Packed() == 0);

    constexpr EntityHandle kH1{42u, 7u};
    static_assert(kH1.Valid());
    static_assert(static_cast<bool>(kH1));
    constexpr u64 kPacked = kH1.Packed();
    static_assert(kPacked == ((u64{7} << 32) | u64{42}));
    constexpr EntityHandle kUnpacked = EntityHandle::Unpack(kPacked);
    static_assert(kUnpacked == kH1);
    static_assert(kUnpacked.index == 42u && kUnpacked.generation == 7u);

    constexpr EntityHandle kMaxH{0xFFFF'FFFFu, 0xFFFF'FFFFu};
    static_assert(EntityHandle::Unpack(kMaxH.Packed()) == kMaxH);

    constexpr EntityHandle kH2{42u, 8u};
    constexpr EntityHandle kH3{43u, 7u};
    static_assert(kH1 < kH3);
    static_assert(kH1 < kH2);
    static_assert(kH1 != kH2);

    CHECK(kUnpacked == kH1);
    CHECK(kH1 < kH2);
    CHECK(kH1 < kH3);
}

void TestTypes() {
    TestScalarTypeSizes();
    TestHandleTypes();
}
} // namespace

TEST_CASE("foundation_base_base") {

    TestChecked();
    TestBytes();
    TestReader();
    TestHash();
    TestTypes();
}

TEST_CASE("core::AchievementRegistry registers, tracks progress, unlocks, and round-trips state") {
    AchievementRegistry reg{};
    const StrID id_a("ach.first");
    const StrID id_b("ach.ten");
    CHECK(reg.Register(
        AchievementDef{.id = id_a, .title = "First", .description = "First unlock", .target_progress = 1}));
    CHECK_FALSE(reg.Register(AchievementDef{.id = id_a, .title = "Dup", .description = "Dup", .target_progress = 1}));
    CHECK(reg.Register(AchievementDef{.id = id_b, .title = "Ten", .description = "Reach 10", .target_progress = 10}));
    CHECK(reg.TotalCount() == 2u);
    CHECK(reg.UnlockedCount() == 0u);

    CHECK_FALSE(reg.Increment(id_b, 4, 10u));
    CHECK_FALSE(reg.IsUnlocked(id_b));
    CHECK(reg.Increment(id_b, 6, 20u));
    CHECK(reg.IsUnlocked(id_b));
    CHECK(reg.Unlock(id_a, 30u));
    CHECK(reg.UnlockedCount() == 2u);

    std::vector<StrID> drained{};
    reg.DrainNewlyUnlocked(drained);
    CHECK(drained.size() == 2u);
    CHECK_FALSE(reg.HasPendingUnlocks());

    const auto snap = reg.CaptureState();
    reg.ResetProgress();
    CHECK(reg.UnlockedCount() == 0u);
    reg.RestoreState(snap);
    CHECK(reg.UnlockedCount() == 2u);
    CHECK(reg.IsUnlocked(id_a));
    CHECK(reg.IsUnlocked(id_b));

    // Boundary saturation (Audit #9): INT64_MAX target + large delta must not signed-overflow.
    const StrID id_max("ach.max");
    constexpr i64 kI64Max = std::numeric_limits<i64>::max();
    CHECK(reg.Register(
        AchievementDef{.id = id_max, .title = "Max", .description = "Boundary", .target_progress = kI64Max}));
    CHECK_FALSE(reg.Increment(id_max, kI64Max - 5, 40u));
    CHECK(reg.Increment(id_max, kI64Max, 50u));
    const auto max_prog = reg.Progress(id_max);
    REQUIRE(max_prog.has_value());
    CHECK(max_prog->current == kI64Max);
    CHECK(max_prog->unlocked);
}

} // namespace base_section

namespace fn_view_test_section {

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

} // namespace fn_view_test_section

namespace primitives_test_section {

namespace {

TEST_CASE("primitives: Segment2D/3D, Triangle2D/3D, Quad2D/3D, and short names") {
    constexpr Segment2D kS2{{0.0f, 0.0f}, {10.0f, 0.0f}};
    static_assert(kS2.LengthSq() == 100.0f);
    static_assert(kS2.at(0.25f) == Vec2{2.5f, 0.0f});
    static_assert(kS2.ClosestPoint(Vec2{4.0f, 5.0f}) == Vec2{4.0f, 0.0f});
    static_assert(kS2.ClosestPoint(Vec2{-3.0f, 2.0f}) == Vec2{0.0f, 0.0f});
    CHECK(kS2.Length() == doctest::Approx(10.0f));

    constexpr Segment3D kS3{{0.0f, 0.0f, 0.0f}, {0.0f, 3.0f, 4.0f}};
    static_assert(kS3.LengthSq() == 25.0f);
    static_assert(kS3.ClosestPoint(Vec3{2.0f, 6.0f, 8.0f}) == Vec3{0.0f, 3.0f, 4.0f});
    CHECK(kS3.Length() == doctest::Approx(5.0f));

    constexpr Triangle2D kT2{{0.0f, 0.0f}, {4.0f, 0.0f}, {0.0f, 3.0f}};
    static_assert(kT2.Area() == 6.0f);
    CHECK(kT2.Centroid().x == doctest::Approx(4.0f / 3.0f));
    CHECK(kT2.Centroid().y == doctest::Approx(1.0f));

    const Triangle3D t3{{0.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}, {0.0f, 2.0f, 0.0f}};
    CHECK(t3.Area() == doctest::Approx(2.0f));
    CHECK(t3.Normal() == Vec3{0.0f, 0.0f, 1.0f});

    constexpr Quad2D kQ2{{{{0.0f, 0.0f}, {2.0f, 0.0f}, {2.0f, 2.0f}, {0.0f, 2.0f}}}};
    constexpr auto kQ2Tris = kQ2.ToTriangles(QuadOrder::LoopCCW);
    static_assert(kQ2Tris[0].Area() == 2.0f && kQ2Tris[1].Area() == 2.0f);

    const Quad3D q3{{{{0.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}, {2.0f, 2.0f, 0.0f}, {0.0f, 2.0f, 0.0f}}}};
    const auto q3_tris = q3.ToTriangles(QuadOrder::Strip);
    CHECK(q3_tris[0].Area() == doctest::Approx(2.0f));
    CHECK(q3_tris[1].Area() == doctest::Approx(2.0f));

    std::array<u32, 6> indices{};
    CHECK(FillQuadIndices<u32>(indices, 1u, 0u, QuadOrder::LoopCCW) == 6u);
    CHECK(indices == std::array<u32, 6>{0u, 1u, 2u, 0u, 2u, 3u});
    CHECK(FullscreenTriangle().size() == 3u);
}

TEST_CASE("primitives: ray intersections with bounds, plane, and triangle") {
    const f32 nan = std::numeric_limits<f32>::quiet_NaN();
    const Bounds box{Vec3{-1.0f}, Vec3{1.0f}};
    const auto hit_box = IntersectRayBounds(Ray{Vec3{0.0f, 0.0f, 5.0f}, Vec3{0.0f, 0.0f, -1.0f}}, box);
    REQUIRE(hit_box.has_value());
    CHECK(*hit_box == doctest::Approx(4.0f));

    const Plane floor{Vec3{0.0f, 1.0f, 0.0f}, 0.0f};
    const auto hit_plane = IntersectRayPlane(Ray{Vec3{0.0f, 5.0f, 0.0f}, Vec3{0.0f, -1.0f, 0.0f}}, floor);
    REQUIRE(hit_plane.has_value());
    CHECK(*hit_plane == doctest::Approx(5.0f));
    CHECK_FALSE(IntersectRayPlane(Ray{Vec3{0.0f, 5.0f, 0.0f}, Vec3{1.0f, 0.0f, 0.0f}}, floor).has_value());
    CHECK_FALSE(IntersectRayPlane(Ray{Vec3{0.0f, 5.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}}, floor).has_value());
    CHECK_FALSE(IntersectRayPlane(Ray{Vec3{nan, 5.0f, 0.0f}, Vec3{0.0f, -1.0f, 0.0f}}, floor).has_value());

    const Triangle3D tri{Vec3{-1.0f, -1.0f, 0.0f}, Vec3{1.0f, -1.0f, 0.0f}, Vec3{0.0f, 1.0f, 0.0f}};
    const auto hit_tri = IntersectRayTriangle(Ray{Vec3{0.0f, 0.0f, 3.0f}, Vec3{0.0f, 0.0f, -1.0f}}, tri);
    REQUIRE(hit_tri.has_value());
    CHECK(*hit_tri == doctest::Approx(3.0f));

    // Back-face hit (double-sided).
    const auto hit_back = IntersectRayTriangle(Ray{Vec3{0.0f, 0.0f, -4.0f}, Vec3{0.0f, 0.0f, 1.0f}}, tri);
    REQUIRE(hit_back.has_value());
    CHECK(*hit_back == doctest::Approx(4.0f));

    // Miss outside triangle, parallel, and behind ray origin.
    CHECK_FALSE(IntersectRayTriangle(Ray{Vec3{2.0f, 2.0f, 3.0f}, Vec3{0.0f, 0.0f, -1.0f}}, tri).has_value());
    CHECK_FALSE(IntersectRayTriangle(Ray{Vec3{0.0f, 0.0f, 3.0f}, Vec3{1.0f, 0.0f, 0.0f}}, tri).has_value());
    CHECK_FALSE(IntersectRayTriangle(Ray{Vec3{0.0f, 0.0f, -3.0f}, Vec3{0.0f, 0.0f, -1.0f}}, tri).has_value());
}

} // namespace

} // namespace primitives_test_section

namespace raii_test_section {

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

} // namespace raii_test_section

namespace record_section {

namespace {
using namespace core;
using namespace core;

constexpr u32 kStoryTag = 0x54533342u; // "B3ST" bytes
constexpr u32 kPartyTag = 0x53503342u; // "B3PS" bytes
constexpr u32 kSchemaVersion = 1u;

// Staged story and party codec output for populated states. Payload schemas are
// opaque to the base framing contract and must round-trip unchanged.
constexpr std::array<byte, 235> kStoryArchive{
    byte{0x42}, byte{0x33}, byte{0x53}, byte{0x54}, byte{0x01}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0xd7},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x86}, byte{0x5c},
    byte{0x49}, byte{0x86}, byte{0x2a}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0xef}, byte{0xbe}, byte{0xad},
    byte{0xde}, byte{0x07}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x03}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0xf4}, byte{0xff}, byte{0xff}, byte{0xff}, byte{0x63}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x40},
    byte{0xe2}, byte{0x01}, byte{0x00}, byte{0x2b}, byte{0x02}, byte{0x00}, byte{0x00}, byte{0x03}, byte{0x00},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x80}, byte{0xff}, byte{0xff}, byte{0xff}, byte{0x7f}, byte{0x03}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x03}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x01},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x80}, byte{0x00}, byte{0x00},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0xff}, byte{0xff}, byte{0xff},
    byte{0xff}, byte{0xff}, byte{0xff}, byte{0xff}, byte{0xff}, byte{0x02}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x05}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x61}, byte{0x6c}, byte{0x70}, byte{0x68}, byte{0x61}, byte{0x01},
    byte{0x0b}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x6c},
    byte{0x65}, byte{0x67}, byte{0x61}, byte{0x63}, byte{0x79}, byte{0x5f}, byte{0x67}, byte{0x61}, byte{0x74},
    byte{0x65}, byte{0x00}, byte{0x02}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x00}, byte{0x0b}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x6c}, byte{0x65}, byte{0x67}, byte{0x61}, byte{0x63}, byte{0x79}, byte{0x5f}, byte{0x77}, byte{0x69},
    byte{0x64}, byte{0x65}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x80}, byte{0x05}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x74}, byte{0x72}, byte{0x75}, byte{0x73}, byte{0x74}, byte{0x39}, byte{0x30}, byte{0x00}, byte{0x00},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x0c}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x6f}, byte{0x72}, byte{0x63}, byte{0x68}, byte{0x61}, byte{0x72},
    byte{0x64}, byte{0x5f}, byte{0x67}, byte{0x61}, byte{0x74}, byte{0x65}, byte{0x03}, byte{0x00}, byte{0x00},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x61}, byte{0x73}, byte{0x6b}, byte{0x01},
    byte{0x00},
};

constexpr std::array<byte, 260> kPartyArchive{
    byte{0x42}, byte{0x33}, byte{0x50}, byte{0x53}, byte{0x01}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0xf0},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x18}, byte{0xf0},
    byte{0x50}, byte{0xaf}, byte{0x01}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x00}, byte{0x04}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x56}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x02},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x2c}, byte{0x01},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x02}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x90}, byte{0x01}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x90}, byte{0x01}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x00}, byte{0x00}, byte{0x96}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x00}, byte{0x2d}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x0c}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x09},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x07}, byte{0x00},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x05}, byte{0x00}, byte{0x00},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x03}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0xd2}, byte{0x04}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x8c}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x00}, byte{0x00}, byte{0x1e}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x00}, byte{0x01}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x04}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x01},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x04}, byte{0x00},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x02}, byte{0x00}, byte{0x00},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x56}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x05}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x00}, byte{0x00}, byte{0x00}, byte{0x2c}, byte{0x01}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x00}, byte{0x00}, byte{0x02}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x00}, byte{0xd2}, byte{0x04}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00},
    byte{0x2e}, byte{0x16}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00}, byte{0x00},
};

static_assert(kRecordHeaderSize == 20u);

void ExpectError(std::span<const byte> bytes, RecordContract contract, RecordError expected) {
    const auto result = ReadRecord(bytes, contract);
    REQUIRE_FALSE(result.has_value());
    CHECK(result.error() == expected);
}

void CheckStagedArchive(std::span<const byte> staged, u32 tag) {
    const RecordContract contract{tag, kSchemaVersion};
    const auto payload = ReadRecord(staged, contract);
    REQUIRE(payload.has_value());
    CHECK(payload->size() == staged.size() - kRecordHeaderSize);

    std::vector<byte> rebuilt;
    AppendRecord(rebuilt, contract, *payload);
    CHECK(std::ranges::equal(rebuilt, staged));
}

} // namespace

TEST_CASE("foundation_base_record preserves staged archives") {
    CheckStagedArchive(kStoryArchive, kStoryTag);
    CheckStagedArchive(kPartyArchive, kPartyTag);

    CHECK(LoadLe<u32>(kStoryArchive.data()) == kStoryTag);
    CHECK(LoadLe<u32>(kPartyArchive.data()) == kPartyTag);
    CHECK(LoadLe<u32>(kStoryArchive.data() + 4u) == kSchemaVersion);
    CHECK(LoadLe<u32>(kPartyArchive.data() + 4u) == kSchemaVersion);
    CHECK(LoadLe<u64>(kStoryArchive.data() + 8u) == kStoryArchive.size() - kRecordHeaderSize);
    CHECK(LoadLe<u64>(kPartyArchive.data() + 8u) == kPartyArchive.size() - kRecordHeaderSize);
}

TEST_CASE("foundation_base_record rejects malformed framing in order") {
    const std::span<const byte> staged(kStoryArchive);
    const RecordContract contract{kStoryTag, kSchemaVersion};

    for (usize size = 0; size < kRecordHeaderSize; ++size) {
        ExpectError(staged.first(size), contract, RecordError::Truncated);
    }

    std::vector<byte> corrupted(staged.begin(), staged.end());
    corrupted[0] = byte{0};
    corrupted[4] = byte{2};
    corrupted[8] = byte{0};
    corrupted[16] ^= byte{1};
    ExpectError(corrupted, contract, RecordError::BadTag);

    corrupted[0] = staged[0];
    ExpectError(corrupted, contract, RecordError::UnsupportedVersion);

    corrupted[4] = staged[4];
    ExpectError(corrupted, contract, RecordError::SizeMismatch);

    corrupted[8] = staged[8];
    ExpectError(corrupted, contract, RecordError::ChecksumMismatch);

    std::vector<byte> short_payload(staged.begin(), staged.end() - 1);
    ExpectError(short_payload, contract, RecordError::SizeMismatch);

    std::vector<byte> long_payload(staged.begin(), staged.end());
    long_payload.push_back(byte{0});
    ExpectError(long_payload, contract, RecordError::SizeMismatch);
}

TEST_CASE("foundation_base_record accepts empty payloads") {
    std::vector<byte> out{byte{0xaa}};
    AppendRecord(out, {kPartyTag, kSchemaVersion}, std::span<const byte>{});
    const std::span<const byte> record(out.data() + 1u, out.size() - 1u);
    CHECK(record.size() == kRecordHeaderSize);

    const auto payload = ReadRecord(record, {kPartyTag, kSchemaVersion});
    REQUIRE(payload.has_value());
    CHECK(payload->empty());
    CHECK(LoadLe<u64>(record.data() + 8u) == 0u);
    CHECK(LoadLe<u32>(record.data() + 16u) == 0u);
}

} // namespace record_section

namespace types_strings_section {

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

} // namespace types_strings_section
