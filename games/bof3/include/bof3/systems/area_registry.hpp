#pragma once

// Strongly-typed domain identifiers and data-driven catalog/hook registry.
// Eliminates hardcoded area or chapter branches inside C++ systems.

#include <engine/base/containers/small_vector.hpp>
#include <engine/base/containers/string_map.hpp>
#include <engine/base/strings.hpp>

#include <entt/entity/registry.hpp>
#include <functional>

namespace bof3::systems {

constexpr i64 kDefaultBossBaseLevel = 1;
constexpr usize kInlineHookCapacity = 2u;

template <class Tag> struct TypedId {
    core::StrID value{};

    constexpr TypedId() noexcept = default;
    constexpr explicit TypedId(core::StrID raw) noexcept : value(raw) {}
    constexpr explicit TypedId(StrView text) noexcept : value(core::StrID{text}) {}

    [[nodiscard]] constexpr bool empty() const noexcept { return value.empty(); }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return static_cast<bool>(value); }
    constexpr auto operator<=>(const TypedId&) const noexcept = default;
};

struct AreaTag {};
struct WorldTag {};
struct ChapterTag {};
struct BossTag {};
struct MagicTag {};
struct CommuTag {};

using AreaId = TypedId<AreaTag>;
using WorldId = TypedId<WorldTag>;
using ChapterId = TypedId<ChapterTag>;
using BossId = TypedId<BossTag>;
using MagicId = TypedId<MagicTag>;
using CommuId = TypedId<CommuTag>;

struct AreaEntry {
    AreaId id{};
    WorldId world{};
    Str key;
    Str display_name;
    Str data_script;
    core::StrID bgm_id{};
    bool safe_zone = false;
};

struct ChapterEntry {
    ChapterId id{};
    Str key;
    Str display_name;
    Str data_script;
    AreaId entry_area{};
};

struct BossEntry {
    BossId id{};
    Str key;
    Str display_name;
    Str data_script;
    i64 base_level = kDefaultBossBaseLevel;
};

struct MagicEntry {
    MagicId id{};
    Str key;
    Str display_name;
    Str data_script;
};

struct CommuEntry {
    CommuId id{};
    Str key;
    Str display_name;
    Str data_script;
};

using AreaHookFn = std::function<void(entt::registry&, AreaId)>;
using ChapterHookFn = std::function<void(entt::registry&, ChapterId)>;
using BossHookFn = std::function<void(entt::registry&, BossId, entt::entity)>;
using MagicHookFn = std::function<void(entt::registry&, MagicId, entt::entity)>;

class DomainRegistry {
public:
    void RegisterArea(AreaEntry entry);
    void RegisterChapter(ChapterEntry entry);
    void RegisterBoss(BossEntry entry);
    void RegisterMagic(MagicEntry entry);
    void RegisterCommu(CommuEntry entry);

    [[nodiscard]] const AreaEntry* FindArea(StrView key) const noexcept;
    [[nodiscard]] const AreaEntry* FindArea(AreaId id) const noexcept;
    [[nodiscard]] const ChapterEntry* FindChapter(StrView key) const noexcept;
    [[nodiscard]] const BossEntry* FindBoss(StrView key) const noexcept;
    [[nodiscard]] const MagicEntry* FindMagic(StrView key) const noexcept;
    [[nodiscard]] const CommuEntry* FindCommu(StrView key) const noexcept;

    void BindAreaHook(AreaId id, AreaHookFn hook);
    void BindChapterHook(ChapterId id, ChapterHookFn hook);
    void BindBossHook(BossId id, BossHookFn hook);
    void BindMagicHook(MagicId id, MagicHookFn hook);

    usize DispatchAreaEnter(entt::registry& reg, AreaId id) const;
    usize DispatchChapterStart(entt::registry& reg, ChapterId id) const;
    usize DispatchBossSpawn(entt::registry& reg, BossId id, entt::entity boss) const;
    usize DispatchMagicCast(entt::registry& reg, MagicId id, entt::entity caster) const;

    [[nodiscard]] usize AreaCount() const noexcept { return m_areas.size(); }
    [[nodiscard]] usize ChapterCount() const noexcept { return m_chapters.size(); }
    [[nodiscard]] usize BossCount() const noexcept { return m_bosses.size(); }
    [[nodiscard]] usize MagicCount() const noexcept { return m_magics.size(); }
    [[nodiscard]] usize CommuCount() const noexcept { return m_commus.size(); }

private:
    StringMap<AreaEntry> m_areas;
    StringMap<ChapterEntry> m_chapters;
    StringMap<BossEntry> m_bosses;
    StringMap<MagicEntry> m_magics;
    StringMap<CommuEntry> m_commus;

    ankerl::unordered_dense::map<u64, Str> m_area_keys;
    ankerl::unordered_dense::map<u64, core::SmallVector<AreaHookFn, kInlineHookCapacity>> m_area_hooks;
    ankerl::unordered_dense::map<u64, core::SmallVector<ChapterHookFn, kInlineHookCapacity>> m_chapter_hooks;
    ankerl::unordered_dense::map<u64, core::SmallVector<BossHookFn, kInlineHookCapacity>> m_boss_hooks;
    ankerl::unordered_dense::map<u64, core::SmallVector<MagicHookFn, kInlineHookCapacity>> m_magic_hooks;
};

} // namespace bof3::systems
