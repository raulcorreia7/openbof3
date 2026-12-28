#pragma once

#include <bof3/render/ui/portrait_atlas.hpp>
#include <bof3/systems/core/types.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <algorithm>
#include <array>
#include <cstring>

namespace bof3 {
struct Enemy;
namespace party {
struct PartyRoster;
} // namespace party
namespace battle {
struct BattleRoster;
} // namespace battle
} // namespace bof3

namespace bof3::ui {

using ::core::i64;
using ::core::Opt;
using ::core::Span;
using ::core::StrView;
using ::core::u16;
using ::core::u32;
using ::core::u8;
using ::core::usize;

// Minimal zero-allocation sink implemented by retail or document backends to receive ViewModel bindings.
class UIModelSink {
public:
    virtual ~UIModelSink() = default;
    virtual void BindBool(StrView key, bool value) noexcept = 0;
    virtual void BindInt(StrView key, i64 value) noexcept = 0;
    virtual void BindText(StrView key, StrView value) noexcept = 0;
};

// Selectable UI presentation backend controlled by `--ui-backend retail|document`.
enum class UIBackendKind : u8 {
    Retail = 0,
    Document = 1,
};

[[nodiscard]] Opt<UIBackendKind> ParseUIBackendKind(StrView flag_value) noexcept;
[[nodiscard]] StrView UIBackendKindName(UIBackendKind kind) noexcept;

// Fixed-capacity, zero-allocation string buffer for steady-state per-frame ViewModel snapshots.
template <usize Capacity> struct FixedText {
    std::array<char, Capacity> data{};
    u16 length = 0u;

    void Assign(StrView text) noexcept {
        const usize n = std::min(text.size(), Capacity - 1u);
        if (n > 0u) {
            std::memcpy(data.data(), text.data(), n);
        }
        data[n] = '\0';
        length = static_cast<u16>(n);
    }

    [[nodiscard]] StrView View() const noexcept { return StrView{data.data(), length}; }
    [[nodiscard]] bool Empty() const noexcept { return length == 0u; }
    void Clear() noexcept {
        length = 0u;
        data[0] = '\0';
    }
};

inline constexpr usize kMaxPartyHudMembers = 7u;
inline constexpr usize kMaxBattleHudEnemies = 8u;
inline constexpr usize kMaxDialogueChoices = 6u;
inline constexpr usize kMaxSaveBrowserSlots = 15u;

struct ZeroAllocPartyMember {
    FixedText<24> name{};
    u8 portrait_actor = 0u;
    u32 level = 1u;
    i64 hp = 0;
    i64 max_hp = 1;
    i64 ap = 0;
    i64 max_ap = 1;
    bool active = false;
};

struct ZeroAllocEnemy {
    FixedText<32> name{};
    i64 hp = 0;
    i64 max_hp = 1;
    bool alive = false;
};

struct ZeroAllocDialogue {
    FixedText<32> speaker{};
    FixedText<256> body{};
    std::array<FixedText<48>, kMaxDialogueChoices> choices{};
    u8 choice_count = 0u;
    u8 selected_choice = 0u;
    u8 portrait_actor = 0u;
    FacialMood mood = FacialMood::Neutral;
    Viseme viseme = Viseme::Silence;
    bool active = false;
    bool waiting_for_page = false;
};

struct ZeroAllocSaveSlot {
    u8 slot_index = 0u; // 1..15
    u8 port_index = 0u; // 0 = Port 1, 1 = Port 2
    FixedText<16> hero_name{};
    FixedText<16> area_name{};
    FixedText<12> play_clock{};
    u32 level = 0u;
    u32 mod_diff_count = 0u;
    bool occupied = false;
    bool corrupt = false;
    bool has_obs2 = false;
};

enum class SnapshotDirty : u16 {
    None = 0u,
    Backend = 1u << 0u,
    Field = 1u << 1u,
    Party = 1u << 2u,
    Battle = 1u << 3u,
    Dialogue = 1u << 4u,
    SaveSlots = 1u << 5u,
    All = 0x003Fu,
};

[[nodiscard]] constexpr u16 SnapshotDirtyBit(SnapshotDirty flag) noexcept {
    return static_cast<u16>(flag);
}

// Shared zero-allocation UI ViewModel consumed by both `--ui-backend retail` and `--ui-backend document`.
class ZeroAllocUIViewModel {
public:
    ZeroAllocUIViewModel() noexcept = default;

    void SetBackend(UIBackendKind kind) noexcept;
    [[nodiscard]] UIBackendKind Backend() const noexcept { return m_backend; }

    void SetField(StrView area_name, StrView play_clock, i64 zenny) noexcept;
    void SetPartyMember(usize index, StrView name, u8 portrait_actor, u32 level, i64 hp, i64 max_hp, i64 ap, i64 max_ap,
                        bool active) noexcept;
    void SetPartyCount(usize count) noexcept;
    void SetEnemy(usize index, StrView name, i64 hp, i64 max_hp, bool alive) noexcept;
    void SetEnemyCount(usize count) noexcept;
    void SetDialogue(StrView speaker, StrView body, u8 portrait_actor, FacialMood mood, Viseme viseme, bool active,
                     bool waiting_for_page) noexcept;
    void SetDialogueChoices(Span<const StrView> choices, u8 selected) noexcept;
    void SetSaveSlot(usize index, const ZeroAllocSaveSlot& slot) noexcept;
    void SetSaveSlotCount(usize count) noexcept;

    void SyncFromPartyRoster(const party::PartyRoster& roster) noexcept;
    void SyncFromBattleRoster(const battle::BattleRoster& roster, Span<const BattlerId> enemies,
                              Span<const bof3::Enemy> enemy_defs = {}) noexcept;

    [[nodiscard]] u16 DirtyMask() const noexcept { return m_dirty_mask; }
    [[nodiscard]] bool IsDirty() const noexcept { return m_dirty_mask != 0u; }
    void ClearDirty() noexcept { m_dirty_mask = 0u; }

    // Syncs all dirty sections into the attached UIModelSink (retail or document) with zero heap allocations.
    usize SyncToSink(UIModelSink& sink) noexcept;

    [[nodiscard]] StrView AreaName() const noexcept { return m_area_name.View(); }
    [[nodiscard]] StrView PlayClock() const noexcept { return m_play_clock.View(); }
    [[nodiscard]] i64 Zenny() const noexcept { return m_zenny; }
    [[nodiscard]] usize PartyCount() const noexcept { return m_party_count; }
    [[nodiscard]] const ZeroAllocPartyMember& PartyMember(usize i) const noexcept { return m_party[i]; }
    [[nodiscard]] usize EnemyCount() const noexcept { return m_enemy_count; }
    [[nodiscard]] const ZeroAllocEnemy& Enemy(usize i) const noexcept { return m_enemies[i]; }
    [[nodiscard]] const ZeroAllocDialogue& Dialogue() const noexcept { return m_dialogue; }
    [[nodiscard]] usize SaveSlotCount() const noexcept { return m_save_slot_count; }
    [[nodiscard]] const ZeroAllocSaveSlot& SaveSlot(usize i) const noexcept { return m_save_slots[i]; }

private:
    UIBackendKind m_backend = UIBackendKind::Retail;
    FixedText<48> m_area_name{};
    FixedText<16> m_play_clock{};
    i64 m_zenny = 0;
    std::array<ZeroAllocPartyMember, kMaxPartyHudMembers> m_party{};
    usize m_party_count = 0u;
    std::array<ZeroAllocEnemy, kMaxBattleHudEnemies> m_enemies{};
    usize m_enemy_count = 0u;
    ZeroAllocDialogue m_dialogue{};
    std::array<ZeroAllocSaveSlot, kMaxSaveBrowserSlots> m_save_slots{};
    usize m_save_slot_count = 0u;
    u16 m_dirty_mask = SnapshotDirtyBit(SnapshotDirty::All);
};

} // namespace bof3::ui
