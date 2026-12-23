#include <engine/sim/behavior_tree.hpp>

#include <atomic>
#include <cstdlib>
#include <doctest/doctest.h>
#include <entt/entity/registry.hpp>
#include <new>

#if defined(OPENBOF_BT_COUNT_ALLOCS) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
namespace {
thread_local bool g_track_bt_allocs = false;
std::atomic<core::u64> g_bt_alloc_count{0u};
} // namespace

void* operator new(core::usize size) {
    if (g_track_bt_allocs) g_bt_alloc_count.fetch_add(1u, std::memory_order_relaxed);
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

constexpr core::StrID kKeyHp = "hp"_id;
constexpr core::StrID kKeyRage = "rage"_id;
constexpr core::StrID kKeyRatio = "ratio"_id;
constexpr core::StrID kKeyTag = "tag"_id;
constexpr core::StrID kKeyPos = "pos"_id;
constexpr core::StrID kKeyTarget = "target"_id;
constexpr core::StrID kKeyCounter = "counter"_id;
constexpr core::StrID kKeyGuardOpen = "guard_open"_id;
constexpr core::StrID kKeyPick = "pick"_id;
constexpr core::StrID kKeyRunningTicks = "running_ticks"_id;

bool CondGuardOpen(const BtContext& ctx) {
    return ctx.blackboard != nullptr && ctx.blackboard->GetBool(kKeyGuardOpen).value_or(false);
}

bool CondHpLow(const BtContext& ctx) {
    return ctx.blackboard != nullptr && ctx.blackboard->GetI64(kKeyHp).value_or(100) < 50;
}

BtStatus ActSucceed(BtContext& ctx) {
    if (ctx.blackboard != nullptr) {
        const i64 cur = ctx.blackboard->GetI64(kKeyCounter).value_or(0);
        ctx.blackboard->SetI64(kKeyCounter, cur + 1);
    }
    return BtStatus::Success;
}

BtStatus ActFail(BtContext&) {
    return BtStatus::Failure;
}

BtStatus ActRunThenSucceed(BtContext& ctx) {
    if (ctx.blackboard == nullptr) return BtStatus::Failure;
    const i64 rem = ctx.blackboard->GetI64(kKeyRunningTicks).value_or(0);
    if (rem > 0) {
        ctx.blackboard->SetI64(kKeyRunningTicks, rem - 1);
        return BtStatus::Running;
    }
    return BtStatus::Success;
}

BtStatus ActPickA(BtContext& ctx) {
    if (ctx.blackboard != nullptr) ctx.blackboard->SetI64(kKeyPick, 1);
    return BtStatus::Success;
}

BtStatus ActPickB(BtContext& ctx) {
    if (ctx.blackboard != nullptr) ctx.blackboard->SetI64(kKeyPick, 2);
    return BtStatus::Success;
}

BtStatus ActPickC(BtContext& ctx) {
    if (ctx.blackboard != nullptr) ctx.blackboard->SetI64(kKeyPick, 3);
    return BtStatus::Success;
}

BtCallbackTable MakeCallbacks() {
    BtCallbackTable cb;
    cb.RegisterCondition("guard_open"_id, &CondGuardOpen);
    cb.RegisterCondition("hp_low"_id, &CondHpLow);
    cb.RegisterAction("succeed"_id, &ActSucceed);
    cb.RegisterAction("fail"_id, &ActFail);
    cb.RegisterAction("run_then_succeed"_id, &ActRunThenSucceed);
    cb.RegisterAction("pick_a"_id, &ActPickA);
    cb.RegisterAction("pick_b"_id, &ActPickB);
    cb.RegisterAction("pick_c"_id, &ActPickC);
    return cb;
}

TEST_CASE("behavior_tree: typed blackboard in EnTT registry") {
    entt::registry reg;
    const entt::entity e = reg.create();
    const entt::entity other = reg.create();
    auto& bb = reg.emplace<Blackboard>(e, 8u);
    bb.SetBool(kKeyRage, true);
    bb.SetI64(kKeyHp, 42);
    bb.SetF64(kKeyRatio, 0.75);
    bb.SetId(kKeyTag, "boss"_id);
    bb.SetVec3(kKeyPos, Vec3{1.0f, 2.0f, 3.0f});
    bb.SetEntity(kKeyTarget, other);

    CHECK(bb.size() == 6u);
    CHECK(bb.GetBool(kKeyRage) == true);
    CHECK(bb.GetI64(kKeyHp) == 42);
    CHECK(bb.GetF64(kKeyRatio).value_or(0.0) == doctest::Approx(0.75));
    CHECK(bb.GetId(kKeyTag) == Opt<core::StrID>{"boss"_id});
    CHECK(bb.GetVec3(kKeyPos)->z == doctest::Approx(3.0f));
    CHECK(bb.GetEntity(kKeyTarget) == other);
    CHECK_FALSE(bb.GetBool(kKeyHp).has_value());
    CHECK(bb.Erase(kKeyRage));
    CHECK_FALSE(bb.Contains(kKeyRage));
}

TEST_CASE("behavior_tree: sequence, selector, parallel, inverter, repeat, cooldown, guard") {
    const auto cb = MakeCallbacks();

    BtNodeDesc seq_desc{};
    seq_desc.type = BtNodeType::Sequence;
    seq_desc.name = "root_seq";
    seq_desc.children.push_back(BtNodeDesc{.type = BtNodeType::Condition, .name = "hp", .callback = "hp_low"});
    seq_desc.children.push_back(BtNodeDesc{
        .type = BtNodeType::Inverter,
        .name = "inv_fail",
        .children = {BtNodeDesc{.type = BtNodeType::Action, .name = "fail", .callback = "fail"}},
    });
    seq_desc.children.push_back(BtNodeDesc{
        .type = BtNodeType::Repeat,
        .name = "rep3",
        .repeat_count = 3u,
        .children = {BtNodeDesc{.type = BtNodeType::Action, .name = "inc", .callback = "succeed"}},
    });
    seq_desc.children.push_back(BtNodeDesc{
        .type = BtNodeType::Parallel,
        .name = "par",
        .success_threshold = 2u,
        .failure_threshold = 2u,
        .children =
            {
                BtNodeDesc{.type = BtNodeType::Action, .name = "p1", .callback = "succeed"},
                BtNodeDesc{.type = BtNodeType::Action, .name = "p2", .callback = "fail"},
                BtNodeDesc{.type = BtNodeType::Action, .name = "p3", .callback = "succeed"},
            },
    });
    seq_desc.children.push_back(BtNodeDesc{
        .type = BtNodeType::Cooldown,
        .name = "cd",
        .cooldown_sec = 2.0f,
        .children = {BtNodeDesc{
            .type = BtNodeType::Guard,
            .name = "grd",
            .callback = "guard_open",
            .children = {BtNodeDesc{.type = BtNodeType::Action, .name = "work", .callback = "run_then_succeed"}},
        }},
    });

    const auto built = BehaviorTree::Build(seq_desc, cb);
    REQUIRE(built.has_value());
    BtInstance inst;
    inst.Bind(*built);
    Blackboard bb(8u);
    bb.SetI64(kKeyHp, 20);
    bb.SetBool(kKeyGuardOpen, true);
    bb.SetI64(kKeyCounter, 0);
    bb.SetI64(kKeyRunningTicks, 1);
    BtTraceBuffer trace(32u);
    BtContext ctx{.blackboard = &bb, .dt = 0.5f, .trace = &trace};

    CHECK(built->Tick(inst, ctx) == BtStatus::Running);
    CHECK(bb.GetI64(kKeyCounter) == 5);
    CHECK(trace.size() > 0u);
    CHECK(trace.Entries().back().status == BtStatus::Running);

    // Next tick resumes inside the Running cooldown/guard branch and succeeds, starting cooldown.
    CHECK(built->Tick(inst, ctx) == BtStatus::Success);
    CHECK(built->Tick(inst, ctx) == BtStatus::Failure);

    // Advance dt past cooldown (2.0s total) while another branch fails so timers still tick.
    ctx.dt = 2.1f;
    CHECK(built->Tick(inst, ctx) == BtStatus::Success);

    // Closing the guard blocks execution cleanly.
    ctx.dt = 2.1f;
    bb.SetBool(kKeyGuardOpen, false);
    CHECK(built->Tick(inst, ctx) == BtStatus::Failure);
}

TEST_CASE("behavior_tree: JSON loader, validation errors, and deterministic RNG selector") {
    const auto cb = MakeCallbacks();
    constexpr StrView kJson = R"({
        "type": "Selector",
        "name": "rand_sel",
        "random_start": true,
        "children": [
            {"type": "Action", "name": "a", "callback": "pick_a"},
            {"type": "Action", "name": "b", "callback": "pick_b"},
            {"type": "Action", "name": "c", "callback": "pick_c"}
        ]
    })";
    const auto t1 = BehaviorTree::LoadJson(kJson, cb);
    const auto t2 = BehaviorTree::LoadJson(kJson, cb);
    REQUIRE(t1.has_value());
    REQUIRE(t2.has_value());

    BtInstance i1;
    BtInstance i2;
    i1.Bind(*t1);
    i2.Bind(*t2);
    Blackboard bb1(4u);
    Blackboard bb2(4u);
    DeterministicRng rng1(12345u, RngMode::Modern);
    DeterministicRng rng2(12345u, RngMode::Modern);
    BtContext c1{.blackboard = &bb1, .rng = &rng1, .dt = 0.016f};
    BtContext c2{.blackboard = &bb2, .rng = &rng2, .dt = 0.016f};

    for (u32 step = 0u; step < 32u; ++step) {
        CHECK(t1->Tick(i1, c1) == BtStatus::Success);
        CHECK(t2->Tick(i2, c2) == BtStatus::Success);
        CHECK(bb1.GetI64(kKeyPick) == bb2.GetI64(kKeyPick));
    }

    CHECK_FALSE(BehaviorTree::LoadJson("{bad", cb).has_value());
    CHECK_FALSE(BehaviorTree::LoadJson(R"({"type":"Bogus"})", cb).has_value());
    CHECK_FALSE(BehaviorTree::LoadJson(R"({"type":"Action","callback":"nope"})", cb).has_value());
    CHECK_FALSE(BehaviorTree::LoadJson(R"({"type":"Inverter","children":[]})", cb).has_value());
}

TEST_CASE("behavior_tree: zero heap allocations during steady-state ticks") {
    const auto cb = MakeCallbacks();
    constexpr StrView kJson = R"({
        "type": "Sequence",
        "name": "root",
        "children": [
            {"type": "Condition", "name": "hp", "callback": "hp_low"},
            {"type": "Action", "name": "inc", "callback": "succeed"}
        ]
    })";
    const auto tree = BehaviorTree::LoadJson(kJson, cb);
    REQUIRE(tree.has_value());
    BtInstance inst;
    inst.Bind(*tree);
    Blackboard bb(8u);
    bb.SetI64(kKeyHp, 10);
    bb.SetI64(kKeyCounter, 0);
    DeterministicRng rng(99u, RngMode::Modern);
    BtTraceBuffer trace(16u);
    BtContext ctx{.blackboard = &bb, .rng = &rng, .dt = 0.016f, .trace = &trace};

    CHECK(tree->Tick(inst, ctx) == BtStatus::Success);
#if defined(OPENBOF_BT_COUNT_ALLOCS) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_bt_alloc_count.store(0u, std::memory_order_relaxed);
    g_track_bt_allocs = true;
#endif
    for (u32 tick = 0u; tick < 200u; ++tick) {
        CHECK(tree->Tick(inst, ctx) == BtStatus::Success);
    }
#if defined(OPENBOF_BT_COUNT_ALLOCS) && !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    g_track_bt_allocs = false;
    CHECK(g_bt_alloc_count.load(std::memory_order_relaxed) == 0u);
#endif
    CHECK(bb.GetI64(kKeyCounter) == 201);
}

} // namespace
