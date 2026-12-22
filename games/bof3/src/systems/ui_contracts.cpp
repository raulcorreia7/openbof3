#include <bof3/systems/battle.hpp>
#include <bof3/systems/ui_contracts.hpp>

#include <algorithm>

namespace bof3::systems {

namespace {

constexpr f64 kMinAtbRatio = 0.0;
constexpr f64 kMaxAtbRatio = 1.0;

[[nodiscard]] ActorCardView BuildActorCard(const entt::registry& reg, entt::entity entity, bool is_ally) {
    ActorCardView card{};
    card.entity = entity;
    card.is_ally = is_ally;
    card.is_current_turn = reg.all_of<IsCurrentTurn>(entity);

    if (const auto* resolved = reg.try_get<ResolvedAttributes>(entity)) {
        card.level = resolved->level;
        card.max_hp = resolved->max_hp;
        card.max_ap = resolved->max_ap;
    }
    if (const auto* vitals = reg.try_get<Vitals>(entity)) {
        card.hp = vitals->hp;
        card.ap = vitals->ap;
        card.atb_ratio = vitals->atb_threshold > 0.0
                             ? std::clamp(vitals->atb / vitals->atb_threshold, kMinAtbRatio, kMaxAtbRatio)
                             : kMinAtbRatio;
    }
    return card;
}

template <class Queue> [[nodiscard]] auto PopFrontIntent(Queue& queue) {
    using Value = typename Queue::value_type;
    if (queue.empty()) return Opt<Value>{std::nullopt};
    Value front = std::move(queue.front());
    queue.erase(queue.begin());
    return Opt<Value>{std::move(front)};
}

} // namespace

void ClassicMenuUI::Sync(const MenuViewModel& model) {
    m_snapshot = model;
}

Opt<MenuIntent> ClassicMenuUI::PollMenuIntent() {
    return PopFrontIntent(m_menu_queue);
}

Opt<BattleIntent> ClassicMenuUI::PollBattleIntent() {
    return PopFrontIntent(m_battle_queue);
}

void ClassicMenuUI::EnqueueMenuIntent(MenuIntent intent) {
    (void)m_menu_queue.TryPushBack(intent);
}

void ClassicMenuUI::EnqueueBattleIntent(BattleIntent intent) {
    (void)m_battle_queue.TryPushBack(std::move(intent));
}

Span<const ActorCardView> ClassicMenuUI::VisiblePartyPage(usize page, usize page_size) const noexcept {
    if (page_size == 0u || m_snapshot.party_cards.empty()) return {};
    const usize start = page * page_size;
    if (start >= m_snapshot.party_cards.size()) return {};
    const usize count = std::min(page_size, m_snapshot.party_cards.size() - start);
    return {m_snapshot.party_cards.data() + start, count};
}

void ModernMenuUI::Sync(const MenuViewModel& model) {
    m_snapshot = model;
}

Opt<MenuIntent> ModernMenuUI::PollMenuIntent() {
    return PopFrontIntent(m_menu_queue);
}

Opt<BattleIntent> ModernMenuUI::PollBattleIntent() {
    return PopFrontIntent(m_battle_queue);
}

void ModernMenuUI::EnqueueMenuIntent(MenuIntent intent) {
    m_menu_queue.push_back(intent);
}

void ModernMenuUI::EnqueueBattleIntent(BattleIntent intent) {
    m_battle_queue.push_back(std::move(intent));
}

Span<const ActorCardView> ModernMenuUI::AllPartyCards() const noexcept {
    return {m_snapshot.party_cards.data(), m_snapshot.party_cards.size()};
}

Span<const ActorCardView> ModernMenuUI::AllEnemyCards() const noexcept {
    return {m_snapshot.enemy_cards.data(), m_snapshot.enemy_cards.size()};
}

MenuViewModel BuildMenuViewModel(const entt::registry& reg, const PartyRoster& roster, const Inventory* inventory) {
    MenuViewModel model{};
    if (const auto* ctx = reg.ctx().find<BattleContext>(); ctx != nullptr && ctx->rules != nullptr) {
        model.active_ruleset = Str{ctx->rules->RulesetName()};
    }

    for (const entt::entity member : roster.active_members) {
        if (reg.valid(member)) {
            model.party_cards.push_back(BuildActorCard(reg, member, true));
        }
    }

    const auto enemies = reg.view<const IsEnemy>();
    for (const entt::entity enemy : enemies) {
        model.enemy_cards.push_back(BuildActorCard(reg, enemy, false));
    }

    if (inventory != nullptr) {
        model.currency = inventory->currency;
        model.inventory_stacks = inventory->stacks.size();
        model.unique_items = inventory->unique_items.size();
    }
    return model;
}

} // namespace bof3::systems
