#include <bof3/systems/battle.hpp>
#include <bof3/systems/ui_contracts.hpp>

#include <algorithm>

namespace bof3::systems {

namespace {

constexpr f64 kMinAtbRatio = 0.0;
constexpr f64 kMaxAtbRatio = 1.0;

[[nodiscard]] ActorCardView build_actor_card(const entt::registry& reg, entt::entity entity, bool is_ally) {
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

template <class Queue> [[nodiscard]] auto pop_front_intent(Queue& queue) {
    using Value = typename Queue::value_type;
    if (queue.empty()) return Opt<Value>{std::nullopt};
    Value front = std::move(queue.front());
    queue.erase(queue.begin());
    return Opt<Value>{std::move(front)};
}

} // namespace

void ClassicMenuUI::sync(const MenuViewModel& model) {
    snapshot_ = model;
}

Opt<MenuIntent> ClassicMenuUI::poll_menu_intent() {
    return pop_front_intent(menu_queue_);
}

Opt<BattleIntent> ClassicMenuUI::poll_battle_intent() {
    return pop_front_intent(battle_queue_);
}

void ClassicMenuUI::enqueue_menu_intent(MenuIntent intent) {
    (void)menu_queue_.try_push_back(intent);
}

void ClassicMenuUI::enqueue_battle_intent(BattleIntent intent) {
    (void)battle_queue_.try_push_back(std::move(intent));
}

Span<const ActorCardView> ClassicMenuUI::visible_party_page(usize page, usize page_size) const noexcept {
    if (page_size == 0u || snapshot_.party_cards.empty()) return {};
    const usize start = page * page_size;
    if (start >= snapshot_.party_cards.size()) return {};
    const usize count = std::min(page_size, snapshot_.party_cards.size() - start);
    return {snapshot_.party_cards.data() + start, count};
}

void ModernMenuUI::sync(const MenuViewModel& model) {
    snapshot_ = model;
}

Opt<MenuIntent> ModernMenuUI::poll_menu_intent() {
    return pop_front_intent(menu_queue_);
}

Opt<BattleIntent> ModernMenuUI::poll_battle_intent() {
    return pop_front_intent(battle_queue_);
}

void ModernMenuUI::enqueue_menu_intent(MenuIntent intent) {
    menu_queue_.push_back(intent);
}

void ModernMenuUI::enqueue_battle_intent(BattleIntent intent) {
    battle_queue_.push_back(std::move(intent));
}

Span<const ActorCardView> ModernMenuUI::all_party_cards() const noexcept {
    return {snapshot_.party_cards.data(), snapshot_.party_cards.size()};
}

Span<const ActorCardView> ModernMenuUI::all_enemy_cards() const noexcept {
    return {snapshot_.enemy_cards.data(), snapshot_.enemy_cards.size()};
}

MenuViewModel build_menu_view_model(const entt::registry& reg, const PartyRoster& roster, const Inventory* inventory) {
    MenuViewModel model{};
    if (const auto* ctx = reg.ctx().find<BattleContext>(); ctx != nullptr && ctx->rules != nullptr) {
        model.active_ruleset = Str{ctx->rules->ruleset_name()};
    }

    for (const entt::entity member : roster.active_members) {
        if (reg.valid(member)) {
            model.party_cards.push_back(build_actor_card(reg, member, true));
        }
    }

    const auto enemies = reg.view<const IsEnemy>();
    for (const entt::entity enemy : enemies) {
        model.enemy_cards.push_back(build_actor_card(reg, enemy, false));
    }

    if (inventory != nullptr) {
        model.currency = inventory->currency;
        model.inventory_stacks = inventory->stacks.size();
        model.unique_items = inventory->unique_items.size();
    }
    return model;
}

} // namespace bof3::systems
