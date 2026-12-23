#include <engine/sim/state_machine.hpp>

#include <atomic>
#include <cstdlib>
#include <doctest/doctest.h>
#include <new>
#include <vector>

#if defined(OPENBOF_HFSM_COUNT_ALLOCS) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
namespace {
thread_local bool g_track_hfsm_allocs = false;
std::atomic<core::u64> g_hfsm_alloc_count{0u};
} // namespace

void* operator new(core::usize size) {
    if (g_track_hfsm_allocs) g_hfsm_alloc_count.fetch_add(1u, std::memory_order_relaxed);
    void* p = std::malloc(size == 0u ? 1u : size);
    if (p == nullptr) throw std::bad_alloc();
    return p;
}
void operator delete(void* ptr) noexcept {
    std::free(ptr);
}
void operator delete(void* ptr, core::usize) noexcept {
    std::free(ptr);
}
#endif

namespace {

using namespace core;
using namespace core::literals;
using namespace sim;

constexpr core::StrID kStRoot = "root"_id;
constexpr core::StrID kStCombat = "combat"_id;
constexpr core::StrID kStIdle = "idle"_id;
constexpr core::StrID kStAttack = "attack"_id;
constexpr core::StrID kStDodge = "dodge"_id;
constexpr core::StrID kStStun = "stun"_id;
constexpr core::StrID kIntHit = "hit"_id;
constexpr core::StrID kEvStart = "ev_start"_id;
constexpr core::StrID kEvImpact = "ev_impact"_id;
constexpr core::StrID kEvRecover = "ev_recover"_id;

struct LogRecord {
    bool want_attack = false;
    bool allow_low_prio = false;
    bool allow_high_prio = false;
    std::vector<core::StrID> entered{};
    std::vector<core::StrID> exited{};
    std::vector<core::StrID> updated{};
    std::vector<core::StrID> events{};
    bool record = true;
};

void HookEnter(const StateContext& ctx) {
    auto* log = static_cast<LogRecord*>(ctx.user_data);
    if (log != nullptr && log->record) log->entered.push_back(ctx.state_id);
}

void HookExit(const StateContext& ctx) {
    auto* log = static_cast<LogRecord*>(ctx.user_data);
    if (log != nullptr && log->record) log->exited.push_back(ctx.state_id);
}

void HookUpdate(const StateContext& ctx) {
    auto* log = static_cast<LogRecord*>(ctx.user_data);
    if (log != nullptr && log->record) log->updated.push_back(ctx.state_id);
}

void HookNotify(const StateContext& ctx) {
    auto* log = static_cast<LogRecord*>(ctx.user_data);
    if (log != nullptr && log->record) log->events.push_back(ctx.event_id);
}

bool GuardAttack(const StateContext& ctx) {
    const auto* log = static_cast<const LogRecord*>(ctx.user_data);
    return log != nullptr && log->want_attack;
}

bool GuardLowPrio(const StateContext& ctx) {
    const auto* log = static_cast<const LogRecord*>(ctx.user_data);
    return log != nullptr && log->allow_low_prio;
}

bool GuardHighPrio(const StateContext& ctx) {
    const auto* log = static_cast<const LogRecord*>(ctx.user_data);
    return log != nullptr && log->allow_high_prio;
}

Expected<StateMachineDef, Str> BuildCombatDef() {
    return StateMachineBuilder{}
        .AddState({.id = kStRoot,
                   .default_child_id = kStCombat,
                   .on_enter = &HookEnter,
                   .on_update = &HookUpdate,
                   .on_exit = &HookExit})
        .AddState({.id = kStCombat,
                   .parent_id = kStRoot,
                   .default_child_id = kStIdle,
                   .on_enter = &HookEnter,
                   .on_update = &HookUpdate,
                   .on_exit = &HookExit})
        .AddState({.id = kStIdle,
                   .parent_id = kStCombat,
                   .on_enter = &HookEnter,
                   .on_update = &HookUpdate,
                   .on_exit = &HookExit})
        .AddState({.id = kStAttack,
                   .parent_id = kStCombat,
                   .duration_sec = 1.0f,
                   .looping = true,
                   .on_enter = &HookEnter,
                   .on_update = &HookUpdate,
                   .on_exit = &HookExit})
        .AddState({.id = kStDodge,
                   .parent_id = kStCombat,
                   .duration_sec = 0.5f,
                   .on_enter = &HookEnter,
                   .on_update = &HookUpdate,
                   .on_exit = &HookExit})
        .AddState({.id = kStStun,
                   .parent_id = kStRoot,
                   .duration_sec = 0.4f,
                   .on_enter = &HookEnter,
                   .on_update = &HookUpdate,
                   .on_exit = &HookExit})
        .SetInitialState(kStRoot)
        .AddTransition(
            {.from_id = kStIdle, .to_id = kStAttack, .priority = 5, .blend_duration_sec = 0.2f, .guard = &GuardAttack})
        .AddTransition({.from_id = kStAttack, .to_id = kStIdle, .priority = 1, .guard = &GuardLowPrio})
        .AddTransition({.from_id = kStAttack,
                        .to_id = kStDodge,
                        .priority = 10,
                        .blend_duration_sec = 0.1f,
                        .guard = &GuardHighPrio})
        .AddTransition({.to_id = kStStun,
                        .priority = 100,
                        .blend_duration_sec = 0.05f,
                        .is_interrupt = true,
                        .interrupt_tag = kIntHit})
        .AddPhaseNotify(
            {.state_id = kStAttack, .normalized_phase = 0.0f, .event_id = kEvStart, .callback = &HookNotify})
        .AddPhaseNotify(
            {.state_id = kStAttack, .normalized_phase = 0.8f, .event_id = kEvRecover, .callback = &HookNotify})
        .AddPhaseNotify(
            {.state_id = kStAttack, .normalized_phase = 0.4f, .event_id = kEvImpact, .callback = &HookNotify})
        .Build();
}

TEST_CASE("state_machine: nested LCA enter/exit order and top-down updates") {
    const auto def = BuildCombatDef();
    REQUIRE(def.has_value());
    LogRecord log;
    StateMachine fsm;
    fsm.Bind(*def, static_cast<entt::entity>(7u), &log);

    REQUIRE(fsm.ActiveDepth() == 3u);
    CHECK(fsm.ActiveStateId() == kStIdle);
    CHECK(fsm.IsInState(kStRoot));
    CHECK(fsm.IsInState(kStCombat));
    CHECK(log.entered == std::vector<core::StrID>{kStRoot, kStCombat, kStIdle});

    log.entered.clear();
    log.want_attack = true;
    fsm.Update(0.1f, &log);
    CHECK(fsm.ActiveStateId() == kStAttack);
    // LCA is combat, so only idle exits and attack enters.
    CHECK(log.exited == std::vector<core::StrID>{kStIdle});
    CHECK(log.entered == std::vector<core::StrID>{kStAttack});
    CHECK(log.updated == std::vector<core::StrID>{kStRoot, kStCombat, kStAttack});
    CHECK(fsm.IsBlending());
    CHECK(fsm.BlendFromStateId() == kStIdle);
    CHECK(fsm.BlendToStateId() == kStAttack);
    CHECK(fsm.BlendAlpha() == doctest::Approx(0.0f));
}

TEST_CASE("state_machine: guarded priority transitions, blends, and interrupts") {
    const auto def = BuildCombatDef();
    REQUIRE(def.has_value());
    LogRecord log;
    StateMachine fsm;
    fsm.Bind(*def, entt::null, &log);
    log.want_attack = true;
    fsm.Update(0.05f, &log);
    CHECK(fsm.ActiveStateId() == kStAttack);

    // Blend advances deterministically to completion.
    log.want_attack = false;
    fsm.Update(0.1f, &log);
    CHECK(fsm.IsBlending());
    CHECK(fsm.BlendAlpha() == doctest::Approx(0.5f));
    fsm.Update(0.15f, &log);
    CHECK_FALSE(fsm.IsBlending());
    CHECK(fsm.BlendAlpha() == doctest::Approx(1.0f));

    // When both low and high priority guards pass, high priority wins.
    log.exited.clear();
    log.entered.clear();
    log.allow_low_prio = true;
    log.allow_high_prio = true;
    fsm.Update(0.05f, &log);
    CHECK(fsm.ActiveStateId() == kStDodge);

    // Interrupt exits dodge and combat bottom-up, then enters stun (LCA is root).
    log.exited.clear();
    log.entered.clear();
    CHECK(fsm.RequestInterrupt(kIntHit, &log));
    CHECK(fsm.ActiveStateId() == kStStun);
    CHECK(log.exited == std::vector<core::StrID>{kStDodge, kStCombat});
    CHECK(log.entered == std::vector<core::StrID>{kStStun});
    CHECK_FALSE(fsm.RequestInterrupt("unknown"_id, &log));
    CHECK(fsm.ForceState(kStIdle, 0.0f, &log));
    CHECK(fsm.ActiveStateId() == kStIdle);
}

TEST_CASE("state_machine: deterministic sorted phase notifies including loop wrap") {
    const auto def = BuildCombatDef();
    REQUIRE(def.has_value());
    LogRecord log;
    StateMachine fsm;
    fsm.Bind(*def, entt::null, &log);
    log.want_attack = true;
    fsm.Update(0.6f, &log);
    CHECK(log.events == std::vector<core::StrID>{kEvStart, kEvImpact});

    // Crossing 1.0 wraps and emits recover, then wrapped start + impact in exact order.
    log.events.clear();
    fsm.Update(0.9f, &log);
    CHECK(log.events == std::vector<core::StrID>{kEvRecover, kEvStart, kEvImpact});
}

TEST_CASE("state_machine: builder validation and zero-alloc steady-state update") {
    CHECK_FALSE(StateMachineBuilder{}.Build().has_value());
    CHECK_FALSE(StateMachineBuilder{}.AddState({.id = kStIdle}).AddState({.id = kStIdle}).Build().has_value());
    CHECK_FALSE(StateMachineBuilder{}.AddState({.id = kStIdle, .parent_id = kStCombat}).Build().has_value());

    const auto def = BuildCombatDef();
    REQUIRE(def.has_value());
    LogRecord log;
    log.record = false;
    StateMachine fsm;
    fsm.Bind(*def, entt::null, &log);
    log.want_attack = true;
    fsm.Update(0.016f, &log);

#if defined(OPENBOF_HFSM_COUNT_ALLOCS) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_hfsm_alloc_count.store(0u, std::memory_order_relaxed);
    g_track_hfsm_allocs = true;
#endif
    for (u32 i = 0u; i < 200u; ++i) fsm.Update(0.016f, &log);
#if defined(OPENBOF_HFSM_COUNT_ALLOCS) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_track_hfsm_allocs = false;
    CHECK(g_hfsm_alloc_count.load(std::memory_order_relaxed) == 0u);
#endif
}

} // namespace
