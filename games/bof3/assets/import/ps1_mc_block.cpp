#include <bof3/assets/import/retail_tables.hpp>
#include <engine/core/bytes.hpp>

#include <algorithm>
#include <array>
#include <cstring>

namespace bof3::assets::import {
namespace {

constexpr usize kPs1McBlockBytes = 8192u;
constexpr std::array<char, 8> kPs1McMagic{'B', 'O', 'F', '3', 'M', 'C', '0', '1'};
constexpr usize kMcZennyOffset = 8u;
constexpr usize kMcHeroLevelOffset = 12u;
constexpr usize kMcHeroHpOffset = 16u;
constexpr usize kMcHeroPwrOffset = 20u;
constexpr usize kMcAreaIdOffset = 24u;
constexpr usize kMcAreaIdMaxLen = 31u;
constexpr usize kMcItemCountOffset = 56u;
constexpr usize kMcItemsOffset = 64u;
constexpr usize kMcItemStride = 8u;
constexpr usize kMcMaxItems = 64u;
constexpr i64 kMcMaxZenny = 9999999;

[[nodiscard]] u8 XorChecksum(ByteSpan span) noexcept {
    u8 acc = 0;
    for (const byte b : span) {
        acc ^= std::to_integer<u8>(b);
    }
    return acc;
}

} // namespace

std::vector<byte> EncodeSyntheticPs1McBlock(const Ps1MemoryCardImport& data) {
    std::vector<byte> block(kPs1McBlockBytes, byte{0});
    std::memcpy(block.data(), kPs1McMagic.data(), kPs1McMagic.size());
    core::StoreLe<u32>(block.data() + kMcZennyOffset, static_cast<u32>(std::clamp<i64>(data.zenny, 0, kMcMaxZenny)));
    core::StoreLe<u32>(block.data() + kMcHeroLevelOffset, data.hero_level);
    core::StoreLe<u32>(block.data() + kMcHeroHpOffset, static_cast<u32>(std::max<i64>(1, data.hero_hp)));
    core::StoreLe<u32>(block.data() + kMcHeroPwrOffset, static_cast<u32>(std::max<i64>(1, data.hero_pwr)));

    const usize area_len = std::min<usize>(data.area_id.size(), kMcAreaIdMaxLen);
    std::memcpy(block.data() + kMcAreaIdOffset, data.area_id.data(), area_len);

    const usize item_count = std::min<usize>(data.inventory_items.size(), kMcMaxItems);
    core::StoreLe<u32>(block.data() + kMcItemCountOffset, static_cast<u32>(item_count));
    for (usize i = 0; i < item_count; ++i) {
        const usize off = kMcItemsOffset + i * kMcItemStride;
        core::StoreLe<u32>(block.data() + off, static_cast<u32>(data.inventory_items[i].first));
        core::StoreLe<u32>(block.data() + off + sizeof(u32), static_cast<u32>(data.inventory_items[i].second));
    }

    block[kPs1McBlockBytes - 1u] = static_cast<byte>(XorChecksum(ByteSpan{block.data(), kPs1McBlockBytes - 1u}));
    return block;
}

Expected<Ps1MemoryCardImport, Str> ImportPs1MemoryCardBlock(ByteSpan raw_block) {
    if (raw_block.size() != kPs1McBlockBytes) {
        return std::unexpected(Str("invalid PS1 memory-card block size (expected 8192 bytes)"));
    }
    if (std::memcmp(raw_block.data(), kPs1McMagic.data(), kPs1McMagic.size()) != 0) {
        return std::unexpected(Str("invalid PS1 memory-card block magic"));
    }
    const u8 expected_ck = XorChecksum(ByteSpan{raw_block.data(), kPs1McBlockBytes - 1u});
    if (std::to_integer<u8>(raw_block[kPs1McBlockBytes - 1u]) != expected_ck) {
        return std::unexpected(Str("PS1 memory-card block checksum mismatch"));
    }

    Ps1MemoryCardImport out{};
    out.zenny = static_cast<i64>(core::LoadLe<u32>(raw_block.data() + kMcZennyOffset));
    out.hero_level = core::LoadLe<u32>(raw_block.data() + kMcHeroLevelOffset);
    out.hero_hp = static_cast<i64>(core::LoadLe<u32>(raw_block.data() + kMcHeroHpOffset));
    out.hero_pwr = static_cast<i64>(core::LoadLe<u32>(raw_block.data() + kMcHeroPwrOffset));

    const char* area_ptr = reinterpret_cast<const char*>(raw_block.data() + kMcAreaIdOffset);
    const void* area_nul = std::memchr(area_ptr, '\0', kMcAreaIdMaxLen);
    const usize area_len =
        area_nul != nullptr ? static_cast<usize>(static_cast<const char*>(area_nul) - area_ptr) : kMcAreaIdMaxLen;
    out.area_id = Str(area_ptr, area_len);

    const u32 item_count =
        std::min<u32>(core::LoadLe<u32>(raw_block.data() + kMcItemCountOffset), static_cast<u32>(kMcMaxItems));
    out.inventory_items.reserve(item_count);
    for (u32 i = 0; i < item_count; ++i) {
        const usize off = kMcItemsOffset + static_cast<usize>(i) * kMcItemStride;
        const u64 proto_id = core::LoadLe<u32>(raw_block.data() + off);
        const i64 qty = static_cast<i64>(core::LoadLe<u32>(raw_block.data() + off + sizeof(u32)));
        out.inventory_items.emplace_back(proto_id, qty);
    }
    return out;
}

} // namespace bof3::assets::import
