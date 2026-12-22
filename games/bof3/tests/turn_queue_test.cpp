#include <bof3/turn_queue.hpp>
#include <bof3/types.hpp>

#include <array>
#include <doctest/doctest.h>
#include <optional>
#include <utility>
#include <vector>

namespace {

using TurnQueue = bof3::TurnQueue;
using Index = bof3::usize;

constexpr Index empty_id = static_cast<Index>(-1);

template <bof3::usize N> using OptionalSlots = std::array<std::optional<Index>, N>;

template <bof3::usize N> TurnQueue::Slots slots_over(OptionalSlots<N>& values) {
    return TurnQueue::Slots::over(values);
}

TurnQueue::CancelResult reference_cancel(const TurnQueue::CancelState& state) {
    if (state.player) return {TurnQueue::kCommandExamine, true, true};
    return {TurnQueue::kCommandExamine, true, false};
}

bool reference_reprisal(const TurnQueue::ReprisalInput& input, Index threshold, bof3::i32 roll) {
    if (input.pending) return false;
    if (input.examining) return false;
    if (input.active_battler < input.party_count) return false;
    if (input.blocked_status) return false;
    if (input.action_type == TurnQueue::kActionAbility && input.action_id == TurnQueue::kTimedBlow) return false;
    if (input.action_locked && !input.suppression_exempt) return false;
    if (!input.reprisal) return std::cmp_less(roll, threshold);
    return true;
}

struct AttackContext {
    mutable std::vector<Index> log;
    mutable Index selected{};

    void select_member(Index member) const {
        log.push_back(100 + member);
        selected = member;
    }
    Index selected_member() const {
        log.push_back(300);
        return selected;
    }
    void set_command_type(Index member, Index type) const {
        log.push_back(200 + member);
        log.push_back(type);
    }
    void set_command_target(Index member, Index target) const {
        log.push_back(400 + member);
        log.push_back(target);
    }
    void set_command_count(Index count) const { log.push_back(500 + count); }
};

struct ReprisalContext {
    mutable std::vector<Index> log;
    Index threshold{};
    bof3::i32 roll{};

    void clear_pending() const { log.push_back(1); }
    Index filter_chance(Index chance, Index slot) const {
        log.push_back(2);
        log.push_back(chance);
        log.push_back(slot);
        return threshold;
    }
    bof3::i32 roll_percent() const {
        log.push_back(3);
        return roll;
    }
};

TurnQueue::ReprisalInput base_reprisal() {
    return {false, false, false, 3u, 3u, false, 0u, 0u, false, false, 40u, 2u};
}

TEST_CASE("TurnQueue exposes the pinned command and action layout and defaults") {
    TurnQueue policy;
    REQUIRE(policy.valid());
    CHECK(TurnQueue::kCommandExamine == 0);
    CHECK(TurnQueue::kCommandAttack == 1);
    CHECK(TurnQueue::kActionAbility == 4);
    CHECK(TurnQueue::kTimedBlow == 161);

    std::array<std::optional<Index>, 1> order{};
    CHECK(policy.queue_attack_commands({0, slots_over(order), 0}, {}) == 0);
    order[0] = 4;
    CHECK(policy.queue_attack_commands({0, slots_over(order), 1}, {}) == 0);
    CHECK_FALSE(policy.can_party_reprisal(base_reprisal(), {}));
    auto pending = base_reprisal();
    pending.pending = true;
    CHECK_FALSE(policy.can_party_reprisal(pending, {}));
    CHECK_FALSE(policy.can_party_reprisal({false, true, false, 3, 3, false, 0, 0, false, false, 40, 0}, {}));
}

TEST_CASE("TurnQueue cancel clears defending and pose rules for party and enemy") {
    TurnQueue policy;
    for (bof3::u32 command = 0; command < 8; ++command) {
        for (const bool defending : {false, true}) {
            for (const bool alt_pose : {false, true}) {
                const TurnQueue::CancelState party{true, static_cast<Index>(command), defending, alt_pose};
                const auto actual = policy.cancel(party);
                const auto expected = reference_cancel(party);
                CHECK(actual.command_type == expected.command_type);
                CHECK(actual.clear_defending == expected.clear_defending);
                CHECK(actual.clear_ability_alt_pose == expected.clear_ability_alt_pose);

                const TurnQueue::CancelState enemy{false, static_cast<Index>(command), defending, alt_pose};
                const auto enemy_actual = policy.cancel(enemy);
                const auto enemy_expected = reference_cancel(enemy);
                CHECK(enemy_actual.command_type == enemy_expected.command_type);
                CHECK(enemy_actual.clear_defending == enemy_expected.clear_defending);
                CHECK(enemy_actual.clear_ability_alt_pose == enemy_expected.clear_ability_alt_pose);
                CHECK_FALSE(enemy_actual.clear_ability_alt_pose);
            }
        }
    }
}

TEST_CASE("TurnQueue clear_turn removes every matching wide ID over any span length") {
    TurnQueue policy;
    std::array<std::optional<Index>, 8> order{{
        Index{1},
        Index{2},
        Index{1},
        std::nullopt,
        Index{3},
        Index{1},
        Index{4},
        Index{2},
    }};
    policy.clear_turn(slots_over(order), 1u);
    CHECK(order == std::array<std::optional<Index>, 8>{
                       std::nullopt,
                       Index{2},
                       std::nullopt,
                       std::nullopt,
                       Index{3},
                       std::nullopt,
                       Index{4},
                       Index{2},
                   });

    OptionalSlots<600> wide{};
    for (bof3::usize i = 0; i < wide.size(); ++i) wide[i] = Index{300} + (i % 7u);
    policy.clear_turn(slots_over(wide), 303u);
    for (bof3::usize i = 0; i < wide.size(); ++i) {
        if (i % 7u == 3u)
            CHECK_FALSE(wide[i].has_value());
        else
            CHECK(*wide[i] == Index{300} + (i % 7u));
    }
}

TEST_CASE("TurnQueue insert_first handles wide cursors and battler IDs without byte wrap") {
    TurnQueue policy;
    OptionalSlots<3> order{{Index{10}, Index{20}, Index{30}}};
    auto result = policy.insert_first(2u, 7u, slots_over(order));
    CHECK(result.cursor == 1u);
    CHECK(result.stored);
    CHECK(order == std::array<std::optional<Index>, 3>{{Index{10}, Index{7}, Index{30}}});

    result = policy.insert_first(1u, 9u, slots_over(order));
    CHECK(result.cursor == 0u);
    CHECK(result.stored);
    CHECK(order == std::array<std::optional<Index>, 3>{{Index{9}, Index{7}, Index{30}}});

    result = policy.insert_first(0u, 9u, slots_over(order));
    CHECK(result.cursor == empty_id);
    CHECK_FALSE(result.stored);
    CHECK(order == std::array<std::optional<Index>, 3>{{Index{9}, Index{7}, Index{30}}});

    OptionalSlots<512> wide{};
    result = policy.insert_first(400u, 301u, slots_over(wide));
    CHECK(result.cursor == 399u);
    CHECK(result.stored);
    CHECK(wide[399] == Index{301});
    CHECK_FALSE(wide[0].has_value());

    result = policy.insert_first(513u, 302u, slots_over(wide));
    CHECK(result.cursor == 512u);
    CHECK_FALSE(result.stored);
}

TEST_CASE("TurnQueue queue_attack_commands preserves per-member mutation and callback order") {
    TurnQueue policy;
    OptionalSlots<3> order{{Index{5}, Index{2}, std::nullopt}};
    AttackContext context;
    const auto count = TurnQueue::apply_queue_attacks({0u, slots_over(order), 3u}, context);
    CHECK(count == 2u);
    const std::vector<Index> expected{
        105, 205, 1, 300, 405, 3, 501, 102, 202, 1, 300, 402, 3, 502,
    };
    CHECK(context.log == expected);

    context.log.clear();
    OptionalSlots<3> full_order{{Index{1}, Index{2}, Index{3}}};
    const auto full = TurnQueue::apply_queue_attacks({0u, slots_over(full_order), 3u}, context);
    CHECK(full == 3u);
    CHECK(context.log ==
          std::vector<Index>{
              101, 201, 1, 300, 401, 3, 501, 102, 202, 1, 300, 402, 3, 502, 103, 203, 1, 300, 403, 3, 503,
          });

    context.log.clear();
    CHECK(TurnQueue::apply_queue_attacks({3u, slots_over(order), 3u}, context) == 3u);
    CHECK(context.log.empty());
    CHECK(TurnQueue::apply_queue_attacks({0u, slots_over(order), 0u}, context) == 0u);
    CHECK(context.log.empty());
    CHECK(TurnQueue::apply_queue_attacks({2u, slots_over(order), 3u}, context) == 2u);
    CHECK(context.log.empty());
    TurnQueue::Slots empty_slots{0, nullptr, nullptr, nullptr};
    CHECK(TurnQueue::apply_queue_attacks({0u, empty_slots, 3u}, context) == 0u);
    CHECK(context.log.empty());

    // Re-reading member_index selects the target exactly as the retail loop does.
    struct AliasContext {
        mutable std::vector<Index> log;
        void select_member(Index member) const { log.push_back(member); }
        Index selected_member() const {
            log.push_back(99);
            return 6u;
        }
        void set_command_type(Index member, Index type) const {
            log.push_back(10 + member);
            log.push_back(type);
        }
        void set_command_target(Index member, Index target) const {
            log.push_back(20 + member);
            log.push_back(target);
        }
        void set_command_count(Index count) const { log.push_back(30 + count); }
    };
    AliasContext alias;
    OptionalSlots<2> alias_order{{Index{4}, Index{5}}};
    CHECK(TurnQueue::apply_queue_attacks({0u, slots_over(alias_order), 2u}, alias) == 2u);
    CHECK(alias.log == std::vector<Index>{4, 14, 1, 99, 26, 2, 31, 5, 15, 1, 99, 26, 2, 32});

    // 512 active command slots with wide battler IDs and counts above 255.
    struct CountFixed {
        mutable std::vector<Index> members;
        mutable std::vector<Index> targets;
        mutable std::vector<Index> counts;
        mutable Index selected{};
        void select_member(Index member) const {
            selected = member;
            members.push_back(member);
        }
        Index selected_member() const { return selected; }
        void set_command_type(Index, Index) const {}
        void set_command_target(Index member, Index target) const {
            targets.push_back(member);
            targets.push_back(target);
        }
        void set_command_count(Index count) const { counts.push_back(count); }
    };
    CountFixed wide;
    OptionalSlots<512> active{};
    for (bof3::usize i = 0; i < active.size(); ++i) active[i] = Index{300} + i;
    const auto result = TurnQueue::apply_queue_attacks({0u, slots_over(active), 512u}, wide);
    CHECK(result == 512u);
    CHECK(wide.members.size() == 512u);
    CHECK(wide.members.front() == 300u);
    CHECK(wide.members[1] == 301u);
    CHECK(wide.members.back() == 811u);
    CHECK(wide.targets.size() == 1024u);
    CHECK(wide.targets.front() == 300u);
    CHECK(wide.targets[1] == 512u);
    CHECK(wide.targets.back() == 512u);
    CHECK(wide.counts.size() == 512u);
    CHECK(wide.counts.front() == 1u);
    CHECK(wide.counts.back() == 512u);

    // Start above 255 with wide IDs and a large party count.
    CountFixed large_count;
    OptionalSlots<600> large_order{};
    for (bof3::usize i = 0; i < large_order.size(); ++i) large_order[i] = Index{300} + i;
    const auto large = TurnQueue::apply_queue_attacks({300u, slots_over(large_order), 512u}, large_count);
    CHECK(large == 512u);
    CHECK(large_count.members.front() == 600u);
    CHECK(large_count.members.back() == Index{811u});
    CHECK(large_count.targets.size() == 424u);
    CHECK(large_count.targets.front() == 600u);
    CHECK(large_count.targets[1] == 512u);
    CHECK(large_count.targets.back() == 512u);
    CHECK(large_count.counts.size() == 212u);
    CHECK(large_count.counts.front() == 301u);
    CHECK(large_count.counts.back() == 512u);
}

TEST_CASE("TurnQueue reprisal guards preserve branch order and leave hooks unused on short-circuit") {
    TurnQueue policy;
    {
        auto input = base_reprisal();
        input.pending = true;
        ReprisalContext context;
        context.threshold = 100u;
        context.roll = 0;
        CHECK_FALSE(TurnQueue::apply_party_reprisal(input, context));
        CHECK(context.log == std::vector<Index>{1});
    }
    {
        auto input = base_reprisal();
        input.examining = true;
        input.active_battler = 2u;
        ReprisalContext context;
        CHECK_FALSE(TurnQueue::apply_party_reprisal(input, context));
        CHECK(context.log.empty());
    }
    {
        auto input = base_reprisal();
        input.blocked_status = true;
        ReprisalContext context;
        CHECK_FALSE(TurnQueue::apply_party_reprisal(input, context));
        CHECK(context.log.empty());
    }
    {
        auto input = base_reprisal();
        input.action_type = TurnQueue::kActionAbility;
        input.action_id = TurnQueue::kTimedBlow;
        ReprisalContext context;
        CHECK_FALSE(TurnQueue::apply_party_reprisal(input, context));
        CHECK(context.log.empty());
    }
    {
        auto input = base_reprisal();
        input.action_type = TurnQueue::kActionAbility;
        input.action_id = static_cast<Index>(TurnQueue::kTimedBlow - 1u);
        ReprisalContext context;
        context.threshold = 1u;
        context.roll = 0;
        CHECK(TurnQueue::apply_party_reprisal(input, context));
    }
    {
        auto input = base_reprisal();
        input.action_type = 3u;
        input.action_id = TurnQueue::kTimedBlow;
        ReprisalContext context;
        context.threshold = 1u;
        context.roll = 0;
        CHECK(TurnQueue::apply_party_reprisal(input, context));
    }
    {
        auto input = base_reprisal();
        input.action_locked = true;
        ReprisalContext context;
        CHECK_FALSE(TurnQueue::apply_party_reprisal(input, context));
        CHECK(context.log.empty());
        input.suppression_exempt = true;
        context.threshold = 1u;
        context.roll = 0;
        CHECK(TurnQueue::apply_party_reprisal(input, context));
    }
    {
        // Wide active battler IDs and party sizes above 255.
        auto input = base_reprisal();
        input.active_battler = 512u;
        input.party_count = 512u;
        ReprisalContext context;
        context.threshold = 1u;
        context.roll = 0;
        CHECK(TurnQueue::apply_party_reprisal(input, context));
        CHECK(context.log == std::vector<Index>{2, 40, 2, 3});

        auto party_input = base_reprisal();
        party_input.active_battler = 511u;
        party_input.party_count = 512u;
        CHECK_FALSE(TurnQueue::apply_party_reprisal(party_input, context));
    }
}

TEST_CASE("TurnQueue reprisal chance and roll comparisons match the pinned rule") {
    TurnQueue policy;
    ReprisalContext context;
    context.threshold = 40u;
    context.roll = 39;
    CHECK(TurnQueue::apply_party_reprisal(base_reprisal(), context));
    CHECK(context.log == std::vector<Index>{2, 40, 2, 3});

    context.log.clear();
    context.roll = 40;
    CHECK_FALSE(TurnQueue::apply_party_reprisal(base_reprisal(), context));
    CHECK(context.log == std::vector<Index>{2, 40, 2, 3});

    context.log.clear();
    context.threshold = 0u;
    context.roll = 0;
    CHECK_FALSE(TurnQueue::apply_party_reprisal(base_reprisal(), context));

    context.log.clear();
    context.threshold = 255u;
    context.roll = 99;
    CHECK(TurnQueue::apply_party_reprisal(base_reprisal(), context));

    context.log.clear();
    context.threshold = 40u;
    context.roll = 0;
    auto input = base_reprisal();
    input.reprisal = true;
    CHECK(TurnQueue::apply_party_reprisal(input, context));
    CHECK(context.log.empty());

    // Compare the default rule against the pinned reference across representative states.
    const std::array<Index, 4> chances{{0u, 1u, 40u, 255u}};
    const std::array<bof3::i32, 5> rolls{{0, 1, 39, 40, 99}};
    for (const Index active : {Index{0}, Index{2}, Index{3}, Index{300}, Index{512}}) {
        for (const bool examining : {false, true}) {
            for (const bool reprisal : {false, true}) {
                for (const bool locked : {false, true}) {
                    for (const bool exempt : {false, true}) {
                        for (const bool blocked : {false, true}) {
                            for (const Index chance : chances) {
                                for (const bof3::i32 roll : rolls) {
                                    auto state = base_reprisal();
                                    state.examining = examining;
                                    state.reprisal = reprisal;
                                    state.active_battler = active;
                                    state.party_count = 512u;
                                    state.blocked_status = blocked;
                                    state.action_locked = locked;
                                    state.suppression_exempt = exempt;
                                    state.reprisal_chance = chance;
                                    context.log.clear();
                                    context.threshold = chance;
                                    context.roll = roll;
                                    const bool actual = TurnQueue::apply_party_reprisal(state, context);
                                    CHECK(actual == reference_reprisal(state, chance, roll));
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}

TEST_CASE("TurnQueue lazy reprisal source is read in guard order and short-circuits") {
    TurnQueue policy;
    using Input = TurnQueue::ReprisalInput;
    using Field = TurnQueue::ReprisalField;
    struct LazyState {
        std::vector<Field> reads;
        Index active{3};
        Index party{3};
        bool pending{};
        bool examining{};
        bool reprisal{};
        bool blocked{};
        Index action_type{};
        Index action_id{};
        bool locked{};
        bool exempt{};
        Index chance{40};
        Index slot{2};
    };
    struct Driver {
        LazyState* state{};
        static Index read(const void* context, Field field) noexcept {
            const auto* self = static_cast<const Driver*>(context);
            self->state->reads.push_back(field);
            switch (field) {
            case Field::Pending:
                return self->state->pending ? 1u : 0u;
            case Field::Examining:
                return self->state->examining ? 1u : 0u;
            case Field::Reprisal:
                return self->state->reprisal ? 1u : 0u;
            case Field::ActiveBattler:
                return self->state->active;
            case Field::PartyCount:
                return self->state->party;
            case Field::BlockedStatus:
                return self->state->blocked ? 1u : 0u;
            case Field::ActionType:
                return self->state->action_type;
            case Field::ActionID:
                return self->state->action_id;
            case Field::ActionLocked:
                return self->state->locked ? 1u : 0u;
            case Field::SuppressionExempt:
                return self->state->exempt ? 1u : 0u;
            case Field::ReprisalChance:
                return self->state->chance;
            case Field::Slot:
                return self->state->slot;
            }
            return 0u;
        }
    };

    LazyState state;
    state.pending = true;
    Driver driver{&state};
    const Input::Source source{&driver, &Driver::read};
    Input input{};
    input.source = &source;
    ReprisalContext context;
    CHECK_FALSE(TurnQueue::apply_party_reprisal(input, context));
    CHECK(state.reads == std::vector<Field>{Field::Pending});
    CHECK(context.log == std::vector<Index>{1});

    state = {};
    state.active = 2;
    state.party = 512;
    state.reads = {};
    context.log.clear();
    CHECK_FALSE(TurnQueue::apply_party_reprisal(input, context));
    CHECK(state.reads == std::vector<Field>{
                             Field::Pending,
                             Field::Examining,
                             Field::ActiveBattler,
                             Field::PartyCount,
                         });
    CHECK(context.log.empty());

    state = {};
    state.active = 300;
    state.party = 300;
    state.reads = {};
    context.log.clear();
    context.threshold = 40;
    context.roll = 0;
    CHECK(TurnQueue::apply_party_reprisal(input, context));
    CHECK(state.reads == std::vector<Field>{
                             Field::Pending,
                             Field::Examining,
                             Field::ActiveBattler,
                             Field::PartyCount,
                             Field::BlockedStatus,
                             Field::ActionType,
                             Field::ActionLocked,
                             Field::Reprisal,
                             Field::ReprisalChance,
                             Field::Slot,
                         });
    CHECK(context.log == std::vector<Index>{2, 40, 2, 3});
}

TEST_CASE("TurnQueue callbacks are replaceable without altering defaults") {
    TurnQueue policy;
    TurnQueue custom;
    custom.cancel = [](const TurnQueue::CancelState& state) noexcept {
        return TurnQueue::CancelResult{9u, state.defending, state.ability_alt_pose};
    };
    custom.clear_turn = [](TurnQueue::Slots order, Index battler) noexcept {
        TurnQueue::clear_turn_default(order, battler ^ 1u);
    };
    custom.insert_first = [](Index cursor, Index, TurnQueue::Slots) noexcept {
        return TurnQueue::InsertResult{cursor, false};
    };
    custom.queue_attack_commands = [](const TurnQueue::AttackQueueState& state,
                                      const TurnQueue::AttackEffects&) noexcept {
        return static_cast<Index>(state.command_count + 7u);
    };
    custom.can_party_reprisal = [](const TurnQueue::ReprisalInput&, const TurnQueue::ReprisalEffects&) noexcept {
        return true;
    };

    CHECK(custom.valid());
    const auto custom_cancel = custom.cancel({true, 1u, true, true});
    CHECK(custom_cancel.command_type == 9u);
    CHECK(custom_cancel.clear_defending);
    CHECK(custom_cancel.clear_ability_alt_pose);
    const auto default_cancel = policy.cancel({true, 1u, true, true});
    CHECK(default_cancel.command_type == TurnQueue::kCommandExamine);
    CHECK(default_cancel.clear_defending);
    CHECK(default_cancel.clear_ability_alt_pose);

    OptionalSlots<3> order{{Index{1}, Index{0}, Index{1}}};
    custom.clear_turn(slots_over(order), 1u);
    CHECK(order == std::array<std::optional<Index>, 3>{Index{1}, std::nullopt, Index{1}});
    const auto inserted = custom.insert_first(4u, 7u, slots_over(order));
    CHECK(inserted.cursor == 4u);
    CHECK_FALSE(inserted.stored);
    CHECK(custom.queue_attack_commands({0u, slots_over(order), 1u}, {}) == 7u);
    CHECK(custom.can_party_reprisal(base_reprisal(), {}));

    custom.cancel = nullptr;
    CHECK_FALSE(custom.valid());
    custom.cancel = policy.cancel;
    custom.clear_turn = nullptr;
    CHECK_FALSE(custom.valid());
    custom.clear_turn = policy.clear_turn;
    custom.insert_first = nullptr;
    CHECK_FALSE(custom.valid());
    custom.insert_first = policy.insert_first;
    custom.queue_attack_commands = nullptr;
    CHECK_FALSE(custom.valid());
    custom.queue_attack_commands = policy.queue_attack_commands;
    custom.can_party_reprisal = nullptr;
    CHECK_FALSE(custom.valid());
}

} // namespace
