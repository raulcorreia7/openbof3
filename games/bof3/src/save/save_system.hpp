#pragma once

#include <bof3/components.hpp>
#include <bof3/events.hpp>
#include <bof3/systems/inventory.hpp>
#include <bof3/systems/party.hpp>
#include <bof3/systems/stats.hpp>
#include <bof3/types.hpp>
#include <bof3/world.hpp>
#include <engine/base/io/save_archive.hpp>

#include "menu/field_menu.hpp"
#include "title/opening_flow.hpp"

#include <array>
#include <entt/entity/registry.hpp>
#include <entt/signal/dispatcher.hpp>
#include <vector>

namespace bof3 {

using namespace core;

inline constexpr usize kPs1MemCardSize = 128u * 1024u;
inline constexpr usize kPs1MemCardFrameSize = 128u;
inline constexpr usize kPs1MemCardBlockSize = 8192u;
inline constexpr usize kPs1MemCardSlotCount = 15u;
inline constexpr usize kPs1MemCardMaxSaveBytes = kPs1MemCardSlotCount * kPs1MemCardBlockSize;
inline constexpr u32 kSavePayloadMagic = 0x32533342u; // "B3S2"
inline constexpr u32 kSavePayloadVersion = 2u;

enum class SaveError : u8 {
    None = 0,
    InvalidMagic,
    UnsupportedVersion,
    Truncated,
    ChecksumMismatch,
    CompressionFailed,
    DecompressionFailed,
    Malformed,
    InvalidCardSize,
    InvalidSlot,
    SlotEmpty,
    NoSpace,
    CorruptChain,
};

struct SavedGearRecord {
    core::StrID slot_id{};
    core::StrID prototype_id{};
    Str display_name{};
    i64 item_level = 1;
};

inline constexpr i64 kDefaultSavedHp = 100;
inline constexpr i64 kDefaultSavedAp = 20;
inline constexpr i64 kDefaultSavedExpToNext = 100;
inline constexpr i32 kDefaultSaveZstdLevel = 3;
inline constexpr u32 kDefaultArchiveSlotCount = static_cast<u32>(kPs1MemCardSlotCount);

struct SavedMemberRecord {
    u32 character_id = 0u;
    core::StrID slug{};
    Str name{};
    u8 age_stage = 0u;
    bool joined = true;
    bool active = true;
    bool is_leader = false;
    systems::BaseAttributes base{};
    i64 hp = kDefaultSavedHp;
    i64 ap = kDefaultSavedAp;
    i64 exp = 0;
    i64 exp_to_next = kDefaultSavedExpToNext;
    u32 class_bit = 0u;
    u32 status_mask = 0u;
    i32 fatigue = 0;
    i64 willpower = 0;
    i64 max_willpower = 0;
    ElementalAffinity affinity{};
    core::StrID current_master{};
    i64 levels_under_master = 0;
    std::vector<core::StrID> master_skills{};
    std::vector<u32> learned_abilities{};
    std::vector<u32> learned_enemy_skills{};
    std::vector<core::StrID> unlocked_genes{};
    std::vector<core::StrID> spliced_genes{};
    bool dragon_transformed = false;
    core::StrID dragon_form{};
    std::vector<SavedGearRecord> gear{};
};

struct SavedStackRecord {
    core::StrID item_id{};
    i64 quantity = 0;
    i64 max_stack = 0;
};

struct SavedUniqueItemRecord {
    core::StrID prototype_id{};
    Str display_name{};
    i64 item_level = 1;
};

struct SaveSnapshot {
    SessionState session{};
    std::vector<SavedMemberRecord> members{};
    i64 currency = 0;
    std::vector<SavedStackRecord> stacks{};
    std::vector<SavedUniqueItemRecord> unique_items{};
    std::vector<u64> flags{};
    u64 rng_state = 0u;
};

struct MemoryCardSlotSummary {
    u32 first_slot = 0u; // 1..15
    Str filename{};
    u32 size_bytes = 0u;
    std::vector<u32> blocks{};
};

// Castagnoli CRC-32C (polynomial 0x82F63B78).
[[nodiscard]] u32 Crc32c(ByteSpan bytes) noexcept;

// Captures / restores full live ECS game state into SaveSnapshot.
[[nodiscard]] SaveSnapshot CaptureSnapshot(const GameContext& ctx, const entt::registry& reg);
void RestoreSnapshot(const SaveSnapshot& snap, GameContext& ctx, entt::registry& reg);

// Zstd + CRC32C Save v2 binary payload codec.
[[nodiscard]] Expected<std::vector<byte>, SaveError> EncodeSavePayload(const SaveSnapshot& snap,
                                                                       i32 zstd_level = kDefaultSaveZstdLevel);
[[nodiscard]] Expected<SaveSnapshot, SaveError> DecodeSavePayload(ByteSpan encoded);

// Saves / loads through engine/base/io/save_archive.hpp (emits GameSaved / GameLoaded).
[[nodiscard]] Expected<void, SaveError> SaveToArchive(io::SaveArchive& archive, u32 slot, const SaveSnapshot& snap,
                                                      entt::dispatcher* bus = nullptr);
[[nodiscard]] Expected<SaveSnapshot, SaveError> LoadFromArchive(const io::SaveArchive& archive, u32 slot,
                                                                entt::dispatcher* bus = nullptr);
[[nodiscard]] std::vector<SaveSlotPreview> ListArchivePreviews(const io::SaveArchive& archive,
                                                               u32 slot_count = kDefaultArchiveSlotCount);

// Lossless 128 KiB PS1 .mcr memory card codec. Rejects corrupt/truncated cards without overwriting them.
[[nodiscard]] std::vector<byte> MakeBlankMemoryCard();
[[nodiscard]] bool ValidateMemoryCard(ByteSpan card) noexcept;
[[nodiscard]] Expected<u32, SaveError> WriteMemoryCardSave(MutByteSpan card, StrView filename, ByteSpan payload,
                                                           u32 preferred_slot = 0u);
[[nodiscard]] Expected<std::vector<byte>, SaveError> ReadMemoryCardSave(ByteSpan card, u32 first_slot);
[[nodiscard]] Expected<std::vector<MemoryCardSlotSummary>, SaveError> ListMemoryCardSlots(ByteSpan card);
[[nodiscard]] Expected<void, SaveError> DeleteMemoryCardSave(MutByteSpan card, u32 first_slot);

} // namespace bof3
