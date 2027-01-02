#pragma once

#include <bof3/assets/schema/content.hpp>

#include <vector>

namespace bof3 {

inline constexpr StrView kCookedPackId{"bof3.cooked"};
inline constexpr u32 kCookedEnemyAnimShardSize = 64u;
inline constexpr StrView kCookedHeaderPath{"cooked/bof3/header.bin"};
inline constexpr StrView kCookedCatalogPath{"cooked/bof3/catalog.bin"};
inline constexpr StrView kCookedSpritesPath{"cooked/bof3/sprites.bin"};
inline constexpr StrView kCookedArtPath{"cooked/bof3/art.bin"};
inline constexpr StrView kCookedEnemiesPath{"cooked/bof3/enemies.bin"};
inline constexpr StrView kCookedPartyAnimPath{"cooked/bof3/party_anim.bin"};

struct CookedContentHeader {
    u64 schema = GameContent::kSchema;
    u32 area_count = 0u;
    u32 enemy_anim_shard_count = 0u;
};

[[nodiscard]] Str CookedEnemyAnimShardPath(u32 shard_index);
[[nodiscard]] Str CookedAreaPath(u32 area_index);

[[nodiscard]] std::vector<byte> EncodeCookedHeader(const CookedContentHeader& hdr);
[[nodiscard]] Expected<CookedContentHeader, Str> DecodeCookedHeader(ByteSpan bytes);

[[nodiscard]] std::vector<byte> EncodeCookedCatalog(const GameContent& content);
[[nodiscard]] Expected<void, Str> DecodeCookedCatalog(ByteSpan bytes, GameContent& out);

[[nodiscard]] std::vector<byte> EncodeRenderImageTable(Span<const sim::RenderImage> images, bool sparse);
[[nodiscard]] Expected<std::vector<sim::RenderImage>, Str> DecodeRenderImageTable(ByteSpan bytes);

[[nodiscard]] std::vector<std::vector<byte>> EncodeBattleAnimationShards(Span<const BattleAnimation> anims,
                                                                         u32 max_populated_per_shard);
[[nodiscard]] Expected<void, Str> DecodeBattleAnimationShard(ByteSpan bytes, std::vector<BattleAnimation>& out);

[[nodiscard]] std::vector<byte> EncodeFieldMap(const FieldMap& area);
[[nodiscard]] Expected<FieldMap, Str> DecodeFieldMap(ByteSpan bytes);

} // namespace bof3
