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
    void register_area(AreaEntry entry);
    void register_chapter(ChapterEntry entry);
    void register_boss(BossEntry entry);
    void register_magic(MagicEntry entry);
    void register_commu(CommuEntry entry);

    [[nodiscard]] const AreaEntry* find_area(StrView key) const noexcept;
    [[nodiscard]] const AreaEntry* find_area(AreaId id) const noexcept;
    [[nodiscard]] const ChapterEntry* find_chapter(StrView key) const noexcept;
    [[nodiscard]] const BossEntry* find_boss(StrView key) const noexcept;
    [[nodiscard]] const MagicEntry* find_magic(StrView key) const noexcept;
    [[nodiscard]] const CommuEntry* find_commu(StrView key) const noexcept;

    void bind_area_hook(AreaId id, AreaHookFn hook);
    void bind_chapter_hook(ChapterId id, ChapterHookFn hook);
    void bind_boss_hook(BossId id, BossHookFn hook);
    void bind_magic_hook(MagicId id, MagicHookFn hook);

    usize dispatch_area_enter(entt::registry& reg, AreaId id) const;
    usize dispatch_chapter_start(entt::registry& reg, ChapterId id) const;
    usize dispatch_boss_spawn(entt::registry& reg, BossId id, entt::entity boss) const;
    usize dispatch_magic_cast(entt::registry& reg, MagicId id, entt::entity caster) const;

    [[nodiscard]] usize area_count() const noexcept { return areas_.size(); }
    [[nodiscard]] usize chapter_count() const noexcept { return chapters_.size(); }
    [[nodiscard]] usize boss_count() const noexcept { return bosses_.size(); }
    [[nodiscard]] usize magic_count() const noexcept { return magics_.size(); }
    [[nodiscard]] usize commu_count() const noexcept { return commus_.size(); }

private:
    StringMap<AreaEntry> areas_;
    StringMap<ChapterEntry> chapters_;
    StringMap<BossEntry> bosses_;
    StringMap<MagicEntry> magics_;
    StringMap<CommuEntry> commus_;

    ankerl::unordered_dense::map<u64, Str> area_keys_;
    ankerl::unordered_dense::map<u64, core::SmallVector<AreaHookFn, kInlineHookCapacity>> area_hooks_;
    ankerl::unordered_dense::map<u64, core::SmallVector<ChapterHookFn, kInlineHookCapacity>> chapter_hooks_;
    ankerl::unordered_dense::map<u64, core::SmallVector<BossHookFn, kInlineHookCapacity>> boss_hooks_;
    ankerl::unordered_dense::map<u64, core::SmallVector<MagicHookFn, kInlineHookCapacity>> magic_hooks_;
};

} // namespace bof3::systems
