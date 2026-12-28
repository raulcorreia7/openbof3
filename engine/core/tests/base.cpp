#include <engine/core/achievements.hpp>
#include <engine/core/bytes.hpp>
#include <engine/core/checked.hpp>
#include <engine/core/hash.hpp>
#include <engine/core/types.hpp>

#include <array>
#include <cstdint>
#include <doctest/doctest.h>
#include <limits>
#include <string_view>
#include <vector>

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
