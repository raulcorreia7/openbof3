#include <bof3/domain/area/height_table.hpp>
#include <bof3/domain/cd/lz77_decoder.hpp>
#include <bof3/domain/emi/party_archive.hpp>

#include <array>
#include <doctest/doctest.h>

namespace {

using namespace bof3::domain;
using namespace bof3::domain::area;
using namespace bof3::domain::cd;
using namespace bof3::domain::emi;

constexpr bof3::usize kTestMemBytes = 4096u;
constexpr bof3::u32 kTestRamBase = 0x80000000u;
constexpr bof3::u32 kTestRamOffset = 0x800u;
constexpr bof3::u32 kTestRamMask = 0x7FFu;
constexpr bof3::usize kTestBufBytes = 16u;
constexpr bof3::usize kTestCtxBytes = 0x20u;
constexpr bof3::u8 kTestLiteral3Ctrl = 0x9Du;

std::array<bof3::u8, kTestMemBytes> g_mem{};
bof3::u32 g_loaded_id = 0u;
bof3::i32 g_missing_calls = 0;

bof3::u8* test_host_ptr(bof3::u32 addr) {
    if (addr >= kLz77ScratchpadBase && addr <= kLz77ScratchpadBase + kLz77ScratchSize) {
        return g_mem.data() + (addr - kLz77ScratchpadBase);
    }
    return g_mem.data() + kTestRamOffset + (addr & kTestRamMask);
}

bof3::u32 test_guest_addr(const void* ptr) {
    if (ptr == nullptr) {
        return 0u;
    }
    const auto off = static_cast<bof3::u32>(static_cast<const bof3::u8*>(ptr) - g_mem.data());
    return off < kTestRamOffset ? (kLz77ScratchpadBase + off) : (kTestRamBase + (off - kTestRamOffset));
}

} // namespace

TEST_CASE("engine_misc_wave10_ops: lz77 copy, begin, and streaming decode step") {
    constexpr bof3::u32 kCopyOverlapCount = 6u;
    constexpr bof3::u32 kCopyRleCount = 4u;

    g_mem.fill(0u);
    std::array<bof3::u8, kTestBufBytes> buf{'A', 'B', 0, 0, 0, 0, 0, 0};
    auto* end = lz77_copy_bytes(buf.data() + 2, buf.data(), kCopyOverlapCount);
    CHECK(end == buf.data() + kCopyOverlapCount + 2u);
    CHECK(buf[2] == 'A');
    CHECK(buf[3] == 'B');
    CHECK(buf[6] == 'A');
    CHECK(buf[7] == 'B');

    std::array<bof3::u8, kTestBufBytes> rle{'Z', 0, 0, 0, 0};
    lz77_copy_bytes(rle.data() + 1, rle.data(), kCopyRleCount);
    CHECK(rle[kCopyRleCount] == 'Z');

    const Lz77Ops ops{.host_ptr = &test_host_ptr, .guest_addr = &test_guest_addr};
    std::array<bof3::u8, kTestCtxBytes> ctx{};
    bof3::u8* dest = g_mem.data() + kTestRamOffset;
    lz77_decode_begin(ops, ctx.data(), dest);
    g_mem[kLz77HeaderSize + 0u] = kTestLiteral3Ctrl;
    g_mem[kLz77HeaderSize + 1u] = 'H';
    g_mem[kLz77HeaderSize + 2u] = 'I';
    g_mem[kLz77HeaderSize + 3u] = '!';
    g_mem[kLz77HeaderSize + 4u] = kLz77ControlEnd;
    CHECK(lz77_decode_step(ops, ctx.data()) == kLz77EndStatus);
    CHECK(dest[0] == 'H');
    CHECK(dest[1] == 'I');
    CHECK(dest[2] == '!');
}

TEST_CASE("engine_misc_wave10_ops: party archive lookup, family load, and area height set") {
    constexpr bof3::usize kTestScratchBytes = 8u;
    constexpr bof3::usize kTestBundleBytes = 64u;
    constexpr bof3::u8 kTestWidth = 4u;
    constexpr bof3::u16 kTestHeightWordOffset = 12u;
    constexpr bof3::u8 kTestHeightValue = 0x5Au;
    constexpr bof3::u8 kTestMissingMember = 9u;
    constexpr bof3::u8 kTestMemberC = 4u;
    constexpr bof3::u8 kTestLoadedSlot0 = kEmiLoadedPlBit;
    constexpr bof3::u8 kTestFamilyIndex = 2u;
    constexpr bof3::u8 kTestCodeIndex = 3u;

    std::array<bof3::u8, kPartyArchiveCount * kPartyArchiveMembers> archives{};
    archives.fill(kGameNone);
    archives[0] = 0u;
    archives[1] = 1u;
    archives[2] = 2u;
    archives[kPartyArchiveMembers + 0u] = 0u;
    archives[kPartyArchiveMembers + 1u] = kTestCodeIndex;
    archives[kPartyArchiveMembers + 2u] = kTestMemberC;
    std::array<bof3::u8, kTestScratchBytes> scratch{};
    g_missing_calls = 0;
    CHECK(find_party_archive(kTestCodeIndex, 0u, kGameNone, kGameNone, archives.data(), scratch.data(),
                             []() { ++g_missing_calls; }) == 1u);
    CHECK(g_missing_calls == 0);
    CHECK(find_party_archive(2u, 0u, kGameNone, kTestLoadedSlot0, archives.data(), scratch.data(),
                             []() { ++g_missing_calls; }) == 0u);
    CHECK(find_party_archive(kTestMissingMember, kGameNone, kGameNone, kGameNone, archives.data(), scratch.data(),
                             []() { ++g_missing_calls; }) == kGameNone);
    CHECK(g_missing_calls == 1);

    bof3::u8 loaded = 0u;
    g_loaded_id = 0u;
    load_emi_family(kTestFamilyIndex, kEmiFamilyPl, &loaded, [](bof3::u32 id) { g_loaded_id = id; });
    CHECK(loaded == (kTestFamilyIndex | kEmiLoadedPlBit));
    CHECK(g_loaded_id == kEmiSlotPl + kTestFamilyIndex);
    load_emi_family(kTestCodeIndex, kEmiFamilyPlp, &loaded, [](bof3::u32 id) { g_loaded_id = id; });
    CHECK(loaded == (kTestFamilyIndex | kEmiLoadedPlBit));
    CHECK(g_loaded_id == kEmiSlotPlp + kTestCodeIndex);

    std::array<bof3::u8, kTestBundleBytes> bundle{};
    bundle[0] = kTestWidth;
    write_at<bof3::u16>(bundle.data(), kBundleHeightOffsetField, kTestHeightWordOffset);
    set_area_height(bundle.data(), 2, 1, kTestHeightValue);
    CHECK(bundle[static_cast<bof3::usize>(kTestHeightWordOffset) * static_cast<bof3::usize>(kBundleSectionWordBytes) +
                 2u + kTestWidth] == kTestHeightValue);
}
