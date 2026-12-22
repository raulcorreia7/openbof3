#pragma once

// Narrow UI view-model and typed intent contracts decoupling presentation from game rules.

#include <bof3/systems/inventory.hpp>
#include <bof3/systems/party.hpp>
#include <engine/base/containers/fixed_vector.hpp>
#include <engine/base/containers/small_vector.hpp>
#include <engine/base/strings.hpp>

#include <entt/entity/registry.hpp>

namespace bof3::systems {

constexpr StrView kClassicStyleName = "classic";
constexpr StrView kModernStyleName = "modern";
constexpr usize kInlinePartyCardCapacity = 8u;
constexpr usize kInlineEnemyCardCapacity = 16u;
constexpr usize kInlineIntentCapacity = 8u;
constexpr usize kClassicQueueCapacity = 8u;

struct ActorCardView {
    entt::entity entity = entt::null;
    Str name;
    i64 level = kDefaultLevel;
    i64 hp = 0;
    i64 max_hp = 0;
    i64 ap = 0;
    i64 max_ap = 0;
    f64 atb_ratio = 0.0;
    bool is_current_turn = false;
    bool is_ally = false;
};

struct MenuViewModel {
    Str header;
    Str active_ruleset;
    core::SmallVector<ActorCardView, kInlinePartyCardCapacity> party_cards;
    core::SmallVector<ActorCardView, kInlineEnemyCardCapacity> enemy_cards;
    i64 currency = 0;
    usize inventory_stacks = 0u;
    usize unique_items = 0u;
};

enum class MenuAction : u8 {
    None = 0,
    OpenParty,
    OpenInventory,
    OpenGenes,
    OpenMasters,
    SwapLeader,
    EquipItem,
    CloseMenu,
};

struct MenuIntent {
    MenuAction action = MenuAction::None;
    entt::entity subject = entt::null;
    entt::entity item = entt::null;
    core::StrID slot_id{};
};

enum class BattleAction : u8 {
    None = 0,
    Attack,
    CastSpell,
    Defend,
    UseItem,
    Examine,
    Escape,
};

struct BattleIntent {
    BattleAction action = BattleAction::None;
    entt::entity actor = entt::null;
    core::StrID ability_id{};
    core::SmallVector<entt::entity, kInlineIntentCapacity> targets;
};

class IGameUI {
public:
    virtual ~IGameUI() = default;

    [[nodiscard]] virtual StrView StyleName() const noexcept = 0;
    virtual void Sync(const MenuViewModel& model) = 0;
    [[nodiscard]] virtual Opt<MenuIntent> PollMenuIntent() = 0;
    [[nodiscard]] virtual Opt<BattleIntent> PollBattleIntent() = 0;
    virtual void EnqueueMenuIntent(MenuIntent intent) = 0;
    virtual void EnqueueBattleIntent(BattleIntent intent) = 0;
};

// Classic paginated menu view-model adapter (zero domain mutations).
class ClassicMenuUI final : public IGameUI {
public:
    static constexpr usize kDefaultPageSize = 4u;

    [[nodiscard]] StrView StyleName() const noexcept override { return kClassicStyleName; }
    void Sync(const MenuViewModel& model) override;
    [[nodiscard]] Opt<MenuIntent> PollMenuIntent() override;
    [[nodiscard]] Opt<BattleIntent> PollBattleIntent() override;
    void EnqueueMenuIntent(MenuIntent intent) override;
    void EnqueueBattleIntent(BattleIntent intent) override;

    [[nodiscard]] Span<const ActorCardView> VisiblePartyPage(usize page,
                                                             usize page_size = kDefaultPageSize) const noexcept;
    [[nodiscard]] const MenuViewModel& Snapshot() const noexcept { return m_snapshot; }

private:
    MenuViewModel m_snapshot{};
    core::FixedVector<MenuIntent, kClassicQueueCapacity> m_menu_queue;
    core::FixedVector<BattleIntent, kClassicQueueCapacity> m_battle_queue;
};

// Modern unbounded grid/list menu view-model adapter (displays all N allies and M enemies).
class ModernMenuUI final : public IGameUI {
public:
    [[nodiscard]] StrView StyleName() const noexcept override { return kModernStyleName; }
    void Sync(const MenuViewModel& model) override;
    [[nodiscard]] Opt<MenuIntent> PollMenuIntent() override;
    [[nodiscard]] Opt<BattleIntent> PollBattleIntent() override;
    void EnqueueMenuIntent(MenuIntent intent) override;
    void EnqueueBattleIntent(BattleIntent intent) override;

    [[nodiscard]] Span<const ActorCardView> AllPartyCards() const noexcept;
    [[nodiscard]] Span<const ActorCardView> AllEnemyCards() const noexcept;
    [[nodiscard]] const MenuViewModel& Snapshot() const noexcept { return m_snapshot; }

private:
    MenuViewModel m_snapshot{};
    core::SmallVector<MenuIntent, kInlineIntentCapacity> m_menu_queue;
    core::SmallVector<BattleIntent, kInlineIntentCapacity> m_battle_queue;
};

// Pure read-only projection from EnTT registry into a MenuViewModel.
[[nodiscard]] MenuViewModel BuildMenuViewModel(const entt::registry& reg, const PartyRoster& roster,
                                               const Inventory* inventory = nullptr);

} // namespace bof3::systems
