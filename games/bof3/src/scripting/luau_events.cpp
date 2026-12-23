#include "luau_internal.hpp"
#include "luau_runtime.hpp"

#include <cmath>
#include <utility>

namespace bof3::scripting {

using namespace core::literals;

namespace {

struct EventForwarder {
    sim::LuauHost* host = nullptr;
    const bool* forwarding = nullptr;

    void operator()(core::StrID name, Span<const std::pair<StrView, sim::LuauScalar>> fields) const {
        if (*forwarding) return;
        host->DispatchEvent(name, fields);
    }
};

void SubscribeFieldEvents(sim::EventBus& bus, sim::ConnectionGroup& subs, const EventForwarder& forward) {
    subs.Add(bus.Subscribe<ModeChanged>([forward](const ModeChanged& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"from", Str{ModeName(ev.from)}},
            {"to", Str{ModeName(ev.to)}},
        };
        forward("mode_changed"_id, fields);
    }));
    subs.Add(bus.Subscribe<AreaRequested>([forward](const AreaRequested& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"area_index", static_cast<f64>(ev.area_index)},
            {"spawn_x", static_cast<f64>(ev.spawn.x)},
            {"spawn_y", static_cast<f64>(ev.spawn.y)},
            {"push_return", ev.push_return},
        };
        forward("area_requested"_id, fields);
    }));
    subs.Add(bus.Subscribe<AreaLoaded>([forward](const AreaLoaded& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"area_index", static_cast<f64>(ev.area_index)},
            {"area_id", ev.area_id},
        };
        forward("area_loaded"_id, fields);
    }));
    subs.Add(bus.Subscribe<PortalEntered>([forward](const PortalEntered& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"target_area", static_cast<f64>(ev.target_area)},
            {"dest_x", static_cast<f64>(ev.destination.x)},
            {"dest_y", static_cast<f64>(ev.destination.y)},
            {"return_to_previous", ev.return_to_previous},
        };
        forward("portal_entered"_id, fields);
    }));
    subs.Add(bus.Subscribe<InteractionTriggered>([forward](const InteractionTriggered& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"actor", detail::EntityScalar(ev.actor)},
            {"target", detail::EntityScalar(ev.target)},
            {"placement_id", static_cast<f64>(ev.placement_id)},
        };
        forward("interaction_triggered"_id, fields);
    }));
    subs.Add(bus.Subscribe<ChestOpened>([forward](const ChestOpened& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"chest_id", static_cast<f64>(ev.chest_id)},
            {"item_proto_id", static_cast<f64>(ev.item_proto_id)},
            {"quantity", static_cast<f64>(ev.quantity)},
            {"money", static_cast<f64>(ev.money)},
        };
        forward("chest_opened"_id, fields);
    }));
}

void SubscribeDialogueEvents(sim::EventBus& bus, sim::ConnectionGroup& subs, const EventForwarder& forward) {
    subs.Add(bus.Subscribe<DialogueStarted>([forward](const DialogueStarted& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"area_index", static_cast<f64>(ev.area_index)},
            {"message_index", static_cast<f64>(ev.message_index)},
        };
        forward("dialogue_started"_id, fields);
    }));
    subs.Add(bus.Subscribe<DialogueFinished>([forward](const DialogueFinished& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"message_index", static_cast<f64>(ev.message_index)},
            {"choice", static_cast<f64>(ev.choice)},
        };
        forward("dialogue_finished"_id, fields);
    }));
    subs.Add(bus.Subscribe<ChoicePicked>([forward](const ChoicePicked& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"message_index", static_cast<f64>(ev.message_index)},
            {"choice", static_cast<f64>(ev.choice)},
        };
        forward("choice_picked"_id, fields);
    }));
}

void SubscribeBattleEvents(sim::EventBus& bus, sim::ConnectionGroup& subs, const EventForwarder& forward) {
    subs.Add(bus.Subscribe<BattleStarted>([forward](const BattleStarted& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"area_index", static_cast<f64>(ev.area_index)},
            {"encounter_slot", static_cast<f64>(ev.encounter_slot)},
            {"scripted", ev.scripted},
            {"preemptive", ev.preemptive},
            {"ambush", ev.ambush},
        };
        forward("battle_started"_id, fields);
    }));
    subs.Add(bus.Subscribe<CommandCommitted>([forward](const CommandCommitted& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"actor", detail::EntityScalar(ev.actor)},
            {"action_kind", static_cast<f64>(std::to_underlying(ev.choice.kind))},
            {"action_id", static_cast<f64>(ev.choice.action_id)},
            {"target", detail::EntityScalar(ev.choice.target)},
            {"target_all", ev.choice.target_all},
        };
        forward("command_committed"_id, fields);
    }));
    subs.Add(bus.Subscribe<TurnStarted>([forward](const TurnStarted& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"actor", detail::EntityScalar(ev.actor)},
            {"extra_turn", ev.extra_turn},
        };
        forward("turn_started"_id, fields);
    }));
    subs.Add(bus.Subscribe<ActionExecuted>([forward](const ActionExecuted& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"actor", detail::EntityScalar(ev.actor)},
            {"action_id", static_cast<f64>(ev.action_id)},
        };
        forward("action_executed"_id, fields);
    }));
    subs.Add(bus.Subscribe<SpellCast>([forward](const SpellCast& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"caster", detail::EntityScalar(ev.caster)},
            {"spell_id", static_cast<f64>(ev.spell_id)},
        };
        forward("spell_cast"_id, fields);
    }));
    subs.Add(bus.Subscribe<DamageDealt>([forward](const DamageDealt& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"attacker", detail::EntityScalar(ev.attacker)},
            {"defender", detail::EntityScalar(ev.defender)},
            {"amount", static_cast<f64>(ev.amount)},
            {"critical", ev.critical},
            {"healed", ev.healed},
            {"missed", ev.missed},
        };
        forward("damage_dealt"_id, fields);
    }));
    subs.Add(bus.Subscribe<CombatantFainted>([forward](const CombatantFainted& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"actor", detail::EntityScalar(ev.actor)},
            {"is_ally", ev.is_ally},
        };
        forward("combatant_fainted"_id, fields);
    }));
    subs.Add(bus.Subscribe<DragonTransformed>([forward](const DragonTransformed& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"actor", detail::EntityScalar(ev.actor)},
            {"form_id", static_cast<f64>(ev.form_id)},
            {"active", ev.active},
        };
        forward("dragon_transformed"_id, fields);
    }));
    subs.Add(bus.Subscribe<BossPhaseChanged>([forward](const BossPhaseChanged& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"boss", detail::EntityScalar(ev.boss)},
            {"previous", static_cast<f64>(ev.previous)},
            {"current", static_cast<f64>(ev.current)},
        };
        forward("boss_phase_changed"_id, fields);
    }));
    subs.Add(bus.Subscribe<BattleEnded>([forward](const BattleEnded& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"victory", ev.victory},
            {"escaped", ev.escaped},
            {"party_wiped", ev.party_wiped},
            {"xp", static_cast<f64>(ev.xp)},
            {"money", static_cast<f64>(ev.money)},
        };
        forward("battle_ended"_id, fields);
    }));
}

void SubscribeActivityEvents(sim::EventBus& bus, sim::ConnectionGroup& subs, const EventForwarder& forward) {
    subs.Add(bus.Subscribe<LevelGained>([forward](const LevelGained& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"member", detail::EntityScalar(ev.member)},
            {"new_level", static_cast<f64>(ev.new_level)},
        };
        forward("level_gained"_id, fields);
    }));
    subs.Add(bus.Subscribe<ShopOpened>([forward](const ShopOpened& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"store_index", static_cast<f64>(ev.store_index)},
        };
        forward("shop_opened"_id, fields);
    }));
    subs.Add(bus.Subscribe<InnRested>([forward](const InnRested& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"cost", static_cast<f64>(ev.cost)},
        };
        forward("inn_rested"_id, fields);
    }));
    subs.Add(bus.Subscribe<CampEntered>([forward](const CampEntered& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"area_index", static_cast<f64>(ev.area_index)},
        };
        forward("camp_entered"_id, fields);
    }));
    subs.Add(bus.Subscribe<WorldMapEntered>([forward](const WorldMapEntered& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"from_area", static_cast<f64>(ev.from_area)},
        };
        forward("world_map_entered"_id, fields);
    }));
    subs.Add(bus.Subscribe<FishHooked>([forward](const FishHooked& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"fish_id", static_cast<f64>(ev.fish_id)},
            {"spot_index", static_cast<f64>(ev.spot_index)},
        };
        forward("fish_hooked"_id, fields);
    }));
    subs.Add(bus.Subscribe<FishCaught>([forward](const FishCaught& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"fish_id", static_cast<f64>(ev.fish_id)},
            {"size_cm", static_cast<f64>(ev.size_cm)},
        };
        forward("fish_caught"_id, fields);
    }));
    subs.Add(bus.Subscribe<FairyAssigned>([forward](const FairyAssigned& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"fairy_id", static_cast<f64>(ev.fairy_id)},
            {"job", static_cast<f64>(ev.job)},
        };
        forward("fairy_assigned"_id, fields);
    }));
    subs.Add(bus.Subscribe<GameSaved>([forward](const GameSaved& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"slot", static_cast<f64>(ev.slot)},
        };
        forward("game_saved"_id, fields);
    }));
    subs.Add(bus.Subscribe<GameLoaded>([forward](const GameLoaded& ev) {
        const std::pair<StrView, sim::LuauScalar> fields[]{
            {"slot", static_cast<f64>(ev.slot)},
        };
        forward("game_loaded"_id, fields);
    }));
}

[[nodiscard]] Opt<f64> FindFieldNum(Span<const std::pair<Str, sim::LuauScalar>> fields, StrView key) noexcept {
    for (const auto& [k, v] : fields) {
        if (k != key) continue;
        if (const auto* n = std::get_if<f64>(&v)) return *n;
        if (const auto* b = std::get_if<bool>(&v)) return *b ? 1.0 : 0.0;
    }
    return {};
}

[[nodiscard]] Opt<bool> FindFieldBool(Span<const std::pair<Str, sim::LuauScalar>> fields, StrView key) noexcept {
    for (const auto& [k, v] : fields) {
        if (k != key) continue;
        if (const auto* b = std::get_if<bool>(&v)) return *b;
        if (const auto* n = std::get_if<f64>(&v)) return *n != 0.0;
    }
    return {};
}

[[nodiscard]] Opt<Str> FindFieldStr(Span<const std::pair<Str, sim::LuauScalar>> fields, StrView key) {
    for (const auto& [k, v] : fields) {
        if (k != key) continue;
        if (const auto* s = std::get_if<Str>(&v)) return *s;
    }
    return {};
}

[[nodiscard]] entt::entity EntityFromField(Span<const std::pair<Str, sim::LuauScalar>> fields, StrView key) noexcept {
    const auto num = FindFieldNum(fields, key);
    if (!num || !std::isfinite(*num) || *num < 0.0) return entt::null;
    using Raw = decltype(entt::to_integral(entt::entity{}));
    return static_cast<entt::entity>(static_cast<Raw>(*num));
}

template <class Event> void DispatchScriptEvent(sim::EventBus& bus, bool immediate, Event ev) {
    if (immediate) {
        bus.Trigger<Event>(std::move(ev));
    } else {
        bus.Emit<Event>(std::move(ev));
    }
}

[[nodiscard]] bool EmitFieldScriptEvent(sim::EventBus& bus, core::StrID name,
                                        Span<const std::pair<Str, sim::LuauScalar>> fields, bool immediate) {
    if (name == "mode_changed"_id) {
        ModeChanged ev{};
        if (const auto s = FindFieldStr(fields, "from")) {
            if (const auto m = detail::ParseModeName(*s)) ev.from = *m;
        }
        if (const auto s = FindFieldStr(fields, "to")) {
            if (const auto m = detail::ParseModeName(*s)) ev.to = *m;
        }
        DispatchScriptEvent(bus, immediate, ev);
        return true;
    }
    if (name == "area_requested"_id) {
        DispatchScriptEvent(bus, immediate,
                            AreaRequested{
                                static_cast<u32>(FindFieldNum(fields, "area_index").value_or(0.0)),
                                {static_cast<f32>(FindFieldNum(fields, "spawn_x").value_or(0.0)),
                                 static_cast<f32>(FindFieldNum(fields, "spawn_y").value_or(0.0))},
                                FindFieldBool(fields, "push_return").value_or(false),
                            });
        return true;
    }
    if (name == "area_loaded"_id) {
        DispatchScriptEvent(bus, immediate,
                            AreaLoaded{
                                static_cast<u32>(FindFieldNum(fields, "area_index").value_or(0.0)),
                                FindFieldStr(fields, "area_id").value_or(Str{}),
                            });
        return true;
    }
    if (name == "portal_entered"_id) {
        DispatchScriptEvent(bus, immediate,
                            PortalEntered{
                                static_cast<u32>(FindFieldNum(fields, "target_area").value_or(0.0)),
                                {static_cast<f32>(FindFieldNum(fields, "dest_x").value_or(0.0)),
                                 static_cast<f32>(FindFieldNum(fields, "dest_y").value_or(0.0))},
                                FindFieldBool(fields, "return_to_previous").value_or(false),
                            });
        return true;
    }
    if (name == "interaction_triggered"_id) {
        DispatchScriptEvent(bus, immediate,
                            InteractionTriggered{
                                EntityFromField(fields, "actor"),
                                EntityFromField(fields, "target"),
                                static_cast<u32>(FindFieldNum(fields, "placement_id").value_or(0.0)),
                            });
        return true;
    }
    if (name == "chest_opened"_id) {
        DispatchScriptEvent(bus, immediate,
                            ChestOpened{
                                static_cast<u32>(FindFieldNum(fields, "chest_id").value_or(0.0)),
                                static_cast<u64>(FindFieldNum(fields, "item_proto_id").value_or(0.0)),
                                static_cast<u32>(FindFieldNum(fields, "quantity").value_or(1.0)),
                                static_cast<u32>(FindFieldNum(fields, "money").value_or(0.0)),
                            });
        return true;
    }
    return false;
}

[[nodiscard]] bool EmitDialogueScriptEvent(sim::EventBus& bus, core::StrID name,
                                           Span<const std::pair<Str, sim::LuauScalar>> fields, bool immediate) {
    if (name == "dialogue_started"_id) {
        DispatchScriptEvent(bus, immediate,
                            DialogueStarted{
                                static_cast<u32>(FindFieldNum(fields, "area_index").value_or(0.0)),
                                static_cast<usize>(FindFieldNum(fields, "message_index").value_or(0.0)),
                            });
        return true;
    }
    if (name == "dialogue_finished"_id) {
        DispatchScriptEvent(bus, immediate,
                            DialogueFinished{
                                static_cast<usize>(FindFieldNum(fields, "message_index").value_or(0.0)),
                                static_cast<i32>(FindFieldNum(fields, "choice").value_or(-1.0)),
                            });
        return true;
    }
    if (name == "choice_picked"_id) {
        DispatchScriptEvent(bus, immediate,
                            ChoicePicked{
                                static_cast<usize>(FindFieldNum(fields, "message_index").value_or(0.0)),
                                static_cast<i32>(FindFieldNum(fields, "choice").value_or(0.0)),
                            });
        return true;
    }
    return false;
}

[[nodiscard]] bool EmitBattleScriptEvent(sim::EventBus& bus, core::StrID name,
                                         Span<const std::pair<Str, sim::LuauScalar>> fields, bool immediate) {
    if (name == "battle_started"_id) {
        DispatchScriptEvent(bus, immediate,
                            BattleStarted{
                                static_cast<u32>(FindFieldNum(fields, "area_index").value_or(0.0)),
                                static_cast<u32>(FindFieldNum(fields, "encounter_slot").value_or(0.0)),
                                FindFieldBool(fields, "scripted").value_or(false),
                                FindFieldBool(fields, "preemptive").value_or(false),
                                FindFieldBool(fields, "ambush").value_or(false),
                            });
        return true;
    }
    if (name == "command_committed"_id) {
        CommandChoice choice{};
        choice.kind = static_cast<ActionKind>(static_cast<u8>(FindFieldNum(fields, "action_kind").value_or(0.0)));
        choice.action_id = static_cast<u32>(FindFieldNum(fields, "action_id").value_or(0.0));
        choice.target = EntityFromField(fields, "target");
        choice.target_all = FindFieldBool(fields, "target_all").value_or(false);
        DispatchScriptEvent(bus, immediate, CommandCommitted{EntityFromField(fields, "actor"), choice});
        return true;
    }
    if (name == "turn_started"_id) {
        DispatchScriptEvent(bus, immediate,
                            TurnStarted{
                                EntityFromField(fields, "actor"),
                                FindFieldBool(fields, "extra_turn").value_or(false),
                            });
        return true;
    }
    if (name == "action_executed"_id) {
        DispatchScriptEvent(bus, immediate,
                            ActionExecuted{
                                EntityFromField(fields, "actor"),
                                static_cast<u32>(FindFieldNum(fields, "action_id").value_or(0.0)),
                            });
        return true;
    }
    if (name == "spell_cast"_id) {
        DispatchScriptEvent(bus, immediate,
                            SpellCast{
                                EntityFromField(fields, "caster"),
                                static_cast<u32>(FindFieldNum(fields, "spell_id").value_or(0.0)),
                            });
        return true;
    }
    if (name == "damage_dealt"_id) {
        DispatchScriptEvent(bus, immediate,
                            DamageDealt{
                                EntityFromField(fields, "attacker"),
                                EntityFromField(fields, "defender"),
                                static_cast<i64>(std::llround(FindFieldNum(fields, "amount").value_or(0.0))),
                                FindFieldBool(fields, "critical").value_or(false),
                                FindFieldBool(fields, "healed").value_or(false),
                                FindFieldBool(fields, "missed").value_or(false),
                            });
        return true;
    }
    if (name == "combatant_fainted"_id) {
        DispatchScriptEvent(bus, immediate,
                            CombatantFainted{
                                EntityFromField(fields, "actor"),
                                FindFieldBool(fields, "is_ally").value_or(false),
                            });
        return true;
    }
    if (name == "dragon_transformed"_id) {
        DispatchScriptEvent(bus, immediate,
                            DragonTransformed{
                                EntityFromField(fields, "actor"),
                                static_cast<u32>(FindFieldNum(fields, "form_id").value_or(0.0)),
                                FindFieldBool(fields, "active").value_or(false),
                            });
        return true;
    }
    if (name == "boss_phase_changed"_id) {
        DispatchScriptEvent(bus, immediate,
                            BossPhaseChanged{
                                EntityFromField(fields, "boss"),
                                static_cast<u32>(FindFieldNum(fields, "previous").value_or(0.0)),
                                static_cast<u32>(FindFieldNum(fields, "current").value_or(0.0)),
                            });
        return true;
    }
    if (name == "battle_ended"_id) {
        DispatchScriptEvent(bus, immediate,
                            BattleEnded{
                                FindFieldBool(fields, "victory").value_or(false),
                                FindFieldBool(fields, "escaped").value_or(false),
                                FindFieldBool(fields, "party_wiped").value_or(false),
                                static_cast<i64>(std::llround(FindFieldNum(fields, "xp").value_or(0.0))),
                                static_cast<i64>(std::llround(FindFieldNum(fields, "money").value_or(0.0))),
                            });
        return true;
    }
    return false;
}

void EmitActivityScriptEvent(sim::EventBus& bus, core::StrID name, Span<const std::pair<Str, sim::LuauScalar>> fields,
                             bool immediate) {
    if (name == "level_gained"_id) {
        DispatchScriptEvent(bus, immediate,
                            LevelGained{
                                EntityFromField(fields, "member"),
                                static_cast<i64>(std::llround(FindFieldNum(fields, "new_level").value_or(1.0))),
                            });
    } else if (name == "shop_opened"_id) {
        DispatchScriptEvent(bus, immediate,
                            ShopOpened{static_cast<u32>(FindFieldNum(fields, "store_index").value_or(0.0))});
    } else if (name == "inn_rested"_id) {
        DispatchScriptEvent(bus, immediate, InnRested{static_cast<u32>(FindFieldNum(fields, "cost").value_or(0.0))});
    } else if (name == "camp_entered"_id) {
        DispatchScriptEvent(bus, immediate,
                            CampEntered{static_cast<u32>(FindFieldNum(fields, "area_index").value_or(0.0))});
    } else if (name == "world_map_entered"_id) {
        DispatchScriptEvent(bus, immediate,
                            WorldMapEntered{static_cast<u32>(FindFieldNum(fields, "from_area").value_or(0.0))});
    } else if (name == "fish_hooked"_id) {
        DispatchScriptEvent(bus, immediate,
                            FishHooked{
                                static_cast<u32>(FindFieldNum(fields, "fish_id").value_or(0.0)),
                                static_cast<u32>(FindFieldNum(fields, "spot_index").value_or(0.0)),
                            });
    } else if (name == "fish_caught"_id) {
        DispatchScriptEvent(bus, immediate,
                            FishCaught{
                                static_cast<u32>(FindFieldNum(fields, "fish_id").value_or(0.0)),
                                static_cast<u32>(FindFieldNum(fields, "size_cm").value_or(0.0)),
                            });
    } else if (name == "fairy_assigned"_id) {
        DispatchScriptEvent(bus, immediate,
                            FairyAssigned{
                                static_cast<u32>(FindFieldNum(fields, "fairy_id").value_or(0.0)),
                                static_cast<u32>(FindFieldNum(fields, "job").value_or(0.0)),
                            });
    } else if (name == "game_saved"_id) {
        DispatchScriptEvent(bus, immediate, GameSaved{static_cast<u32>(FindFieldNum(fields, "slot").value_or(0.0))});
    } else if (name == "game_loaded"_id) {
        DispatchScriptEvent(bus, immediate, GameLoaded{static_cast<u32>(FindFieldNum(fields, "slot").value_or(0.0))});
    }
}

} // namespace

void LuauRuntime::ForwardToScript(core::StrID name, Span<const std::pair<StrView, sim::LuauScalar>> fields) {
    if (m_forwarding_from_script) return;
    m_host.DispatchEvent(name, fields);
}

void LuauRuntime::RegisterEventBridge() {
    auto& bus = m_world.EventsBus();
    const EventForwarder forward{&m_host, &m_forwarding_from_script};
    SubscribeFieldEvents(bus, m_event_subscriptions, forward);
    SubscribeDialogueEvents(bus, m_event_subscriptions, forward);
    SubscribeBattleEvents(bus, m_event_subscriptions, forward);
    SubscribeActivityEvents(bus, m_event_subscriptions, forward);

    m_host.SetScriptEventHook([this](core::StrID name, Span<const std::pair<Str, sim::LuauScalar>> fields,
                                     bool immediate) { EmitFromScript(name, fields, immediate); });
}

void LuauRuntime::EmitFromScript(core::StrID name, Span<const std::pair<Str, sim::LuauScalar>> fields, bool immediate) {
    detail::GuardReset guard{m_forwarding_from_script};
    auto& bus = m_world.EventsBus();
    if (EmitFieldScriptEvent(bus, name, fields, immediate)) return;
    if (EmitDialogueScriptEvent(bus, name, fields, immediate)) return;
    if (EmitBattleScriptEvent(bus, name, fields, immediate)) return;
    EmitActivityScriptEvent(bus, name, fields, immediate);
}

} // namespace bof3::scripting
