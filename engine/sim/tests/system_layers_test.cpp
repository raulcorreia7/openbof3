#include <engine/sim/scheduler.hpp>

#include <doctest/doctest.h>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using namespace sim;
using namespace core::literals;
using namespace core;

auto MakePusher(std::vector<std::string>& out) {
    return [&out](std::string label) { return [&out, l = std::move(label)](f64) { out.push_back(l); }; };
}

std::vector<std::string> TickTrace(PhaseScheduler& s, std::vector<std::string>& trace) {
    trace.clear();
    s.Tick(0.0);
    return trace;
}

TEST_CASE("system_layers: registration, field-separated precedence, and tie-breaking") {
    PhaseScheduler s;
    std::vector<std::string> trace;
    auto push = MakePusher(trace);

    CHECK(s.TryRegisterSystem(SimPhase::Sim, "core"_id, push("core")));
    CHECK_FALSE(s.TryRegisterSystem(SimPhase::Sim, "core"_id, push("dup")));
    CHECK_FALSE(s.TryRegisterSystem(SimPhase::PostSim, "core"_id, push("cross")));
    CHECK_FALSE(s.TryRegisterSystem(SimPhase::Count, "bad"_id, push("bad")));
    CHECK_FALSE(s.TryRegisterSystem(SimPhase::Sim, "nofn"_id, SystemFn{}));
    CHECK_FALSE(s.TryRegisterSystem(SimPhase::Sim, StrID{}, push("empty")));

    s.RegisterSystem(SimPhase::Sim, "legacy"_id, push("v1"), 5);
    s.RegisterSystem(SimPhase::Sim, "legacy"_id, push("v2"), 5);
    s.RegisterSystem(SimPhase::PostSim, "legacy"_id, push("cross"));
    CHECK(TickTrace(s, trace) == std::vector<std::string>{"core", "v2"});
    CHECK((s.UnregisterSystem("core"_id) && !s.UnregisterSystem("core"_id) &&
           s.TryRegisterSystem(SimPhase::PostSim, "core"_id, push("post"))));
    CHECK(TickTrace(s, trace) == std::vector<std::string>{"v2", "post"});

    // Field-separated precedence & rollback.
    s.clear();
    const StrID sys = "layered"_id;
    const StrID oa = "mod.a"_id;
    const StrID ob = "mod.b"_id;
    const StrID oc = "mod.c"_id;
    s.RegisterSystem(SimPhase::Sim, sys, push("base"));
    CHECK_FALSE((s.SetOverride("missing"_id, oa, 1, {}, true) || s.SetOverride(sys, StrID{}, 1, {}, true) ||
                 s.RemoveOverride("missing"_id, oa) || s.RemoveOverride(sys, StrID{}) || s.RemoveOverride(sys, oa)));

    CHECK((s.SetOverride(sys, oa, 10, push("a1"), std::nullopt) && s.SetOverride(sys, ob, 5, {}, false)));
    CHECK(TickTrace(s, trace).empty());
    CHECK(s.SetOverride(sys, oc, 20, {}, true));
    CHECK(TickTrace(s, trace) == std::vector<std::string>{"a1"});
    CHECK(s.SetOverride(sys, oa, 10, push("a2"), std::nullopt));
    CHECK(TickTrace(s, trace) == std::vector<std::string>{"a2"});
    CHECK(s.SetOverride(sys, oc, 30, {}, std::nullopt));
    CHECK(TickTrace(s, trace).empty());
    CHECK((s.RemoveOverride(sys, oc) && s.RemoveOverride(sys, oa) && s.RemoveOverride(sys, ob) &&
           !s.RemoveOverride(sys, ob)));
    CHECK(TickTrace(s, trace) == std::vector<std::string>{"base"});

    // Order dominates owner; owner breaks field ties.
    s.clear();
    const StrID tie = "tie"_id;
    const StrID ta = "owner.a"_id;
    const StrID tb = "owner.b"_id;
    const bool a_wins = tb < ta;
    s.RegisterSystem(SimPhase::Sim, tie, push("base"));
    CHECK((s.SetOverride(tie, ta, 7, push("a"), std::nullopt) && s.SetOverride(tie, tb, 7, push("b"), true)));
    CHECK(TickTrace(s, trace) == std::vector<std::string>{a_wins ? "a" : "b"});
    CHECK((s.SetOverride(tie, ta, 7, {}, false) && s.SetOverride(tie, tb, 7, {}, true)));
    CHECK(TickTrace(s, trace) == (a_wins ? std::vector<std::string>{} : std::vector<std::string>{"base"}));
    CHECK((s.SetOverride(tie, ta, 9, {}, false) && s.SetOverride(tie, tb, 8, push("bfn"), true)));
    CHECK(TickTrace(s, trace).empty());
    CHECK(s.SetOverride(tie, ta, 9, push("afn"), true));
    CHECK(TickTrace(s, trace) == std::vector<std::string>{"afn"});
}

TEST_CASE("system_layers: stateful callbacks, dispatch guards, dormant layers, and priority") {
    PhaseScheduler s;
    i32 base_hits = 0;
    i32 base_seq = 0;
    i32 rep_hits = 0;
    i32 rep_seq = 0;
    const StrID sys = "stateful"_id;
    const StrID own = "mod.state"_id;
    const StrID blk = "mod.block"_id;
    s.RegisterSystem(SimPhase::Sim, sys, [&, seq = 0](f64) mutable {
        ++seq;
        ++base_hits;
        base_seq = seq;
    });
    s.Tick(0.0);
    s.Tick(0.0);
    CHECK((base_hits == 2 && base_seq == 2));
    CHECK(s.SetOverride(
        sys, own, 10,
        [&, seq = 0](f64) mutable {
            ++seq;
            ++rep_hits;
            rep_seq = seq;
        },
        std::nullopt));
    s.Tick(0.0);
    s.Tick(0.0);
    CHECK((base_hits == 2 && rep_hits == 2 && rep_seq == 2));
    CHECK(s.SetOverride(sys, blk, 20, {}, false));
    s.Tick(0.0);
    CHECK(rep_hits == 2);
    CHECK(s.RemoveOverride(sys, blk));
    s.Tick(0.0);
    CHECK((rep_hits == 3 && rep_seq == 3));
    CHECK(s.RemoveOverride(sys, own));
    s.Tick(0.0);
    CHECK((base_hits == 3 && base_seq == 3));
    CHECK((s.DisableSystem(sys) && s.EnableSystem(sys)));
    s.Tick(0.0);
    CHECK((base_hits == 4 && base_seq == 4));

    // Structural mutations rejected while dispatching (base and override).
    s.clear();
    u32 r1 = 0u;
    u32 r2 = 0u;
    u32 rr = 0u;
    const StrID f1 = "first"_id;
    const StrID f2 = "second"_id;
    const StrID ex = "mod.ex"_id;
    const StrID in = "mod.in"_id;
    s.RegisterSystem(
        SimPhase::Sim, f1,
        [&](f64) {
            ++r1;
            CHECK(s.Dispatching());
            CHECK_THROWS_AS(s.Tick(0), std::logic_error);
            CHECK_FALSE(s.TryRegisterSystem(SimPhase::Sim, "late"_id, [](f64) {}));
            s.RegisterSystem(SimPhase::Sim, "late_v"_id, [](f64) {});
            CHECK_FALSE((s.SetOverride(
                             f1, in, 50, [](f64) {}, false) ||
                         s.RemoveOverride(f1, ex) || s.UnregisterSystem(f1) || s.DisableSystem(f1) ||
                         s.EnableSystem(f1) || s.ReplaceSystem(f1, [](f64) {}) ||
                         s.WrapSystem(f1, [](f64 dt, const SystemFn& n) { n(dt); }) || s.SetPriority(f2, 99)));
            s.clear();
        },
        0);
    s.RegisterSystem(SimPhase::Sim, f2, [&](f64) { ++r2; }, 10);
    CHECK(s.SetOverride(f1, ex, 0, {}, std::nullopt));
    s.Tick(0.0);
    CHECK((r1 == 1u && r2 == 1u && !s.Dispatching() && !s.DisableSystem("late"_id) && !s.DisableSystem("late_v"_id) &&
           !s.RemoveOverride(f1, in) && s.RemoveOverride(f1, ex)));
    CHECK((s.SetOverride(
               f1, in, 50,
               [&](f64) {
                   ++rr;
                   CHECK_FALSE(s.SetOverride(f1, in, 50, {}, true));
                   s.clear();
               },
               true) &&
           s.DisableSystem(f2)));
    s.Tick(0.0);
    CHECK((rr == 1u && !s.Dispatching() && s.RemoveOverride(f1, in)));

    // Dormant layers survive detach/reactivate and drop cleanly while dormant.
    s.clear();
    std::vector<std::string> trace;
    auto push = MakePusher(trace);
    const StrID d = "dormant"_id;
    const StrID oa = "mod.a"_id;
    const StrID ob = "mod.b"_id;
    s.RegisterSystem(SimPhase::Sim, d, push("base1"));
    CHECK((s.SetOverride(d, oa, 20, push("a"), std::nullopt) && s.SetOverride(d, ob, 10, push("b"), std::nullopt)));
    CHECK(TickTrace(s, trace) == std::vector<std::string>{"a"});
    CHECK((s.UnregisterSystem(d) && !s.UnregisterSystem(d)));
    CHECK(TickTrace(s, trace).empty());
    CHECK_FALSE(
        (s.TryRegisterSystem(SimPhase::Count, d, push("bad")) || s.TryRegisterSystem(SimPhase::Sim, d, SystemFn{})));
    CHECK((s.RemoveOverride(d, oa) && !s.RemoveOverride(d, oa) &&
           s.TryRegisterSystem(SimPhase::PostSim, d, push("base2"))));
    CHECK(TickTrace(s, trace) == std::vector<std::string>{"b"});
    CHECK((s.UnregisterSystem(d) && s.RemoveOverride(d, ob) && s.TryRegisterSystem(SimPhase::Sim, d, push("base3"))));
    CHECK(TickTrace(s, trace) == std::vector<std::string>{"base3"});

    // SetPriority reordering & tie-break by id.
    s.clear();
    const StrID alpha = "alpha"_id;
    const StrID beta = "beta"_id;
    const bool a_first = alpha < beta;
    s.RegisterSystem(SimPhase::Sim, alpha, push("a"));
    s.RegisterSystem(SimPhase::Sim, beta, push("b"));
    CHECK(TickTrace(s, trace) == (a_first ? std::vector<std::string>{"a", "b"} : std::vector<std::string>{"b", "a"}));
    CHECK(s.SetPriority(beta, -1));
    CHECK(TickTrace(s, trace) == std::vector<std::string>{"b", "a"});
    CHECK(s.SetPriority(alpha, -1));
    CHECK(TickTrace(s, trace) == (a_first ? std::vector<std::string>{"a", "b"} : std::vector<std::string>{"b", "a"}));
    CHECK_FALSE(s.SetPriority("missing"_id, 5));
    CHECK((s.UnregisterSystem(alpha) && !s.SetPriority(alpha, -2) &&
           s.TryRegisterSystem(SimPhase::Sim, alpha, push("a2"), 5) && s.SetPriority(alpha, -5)));
    CHECK(TickTrace(s, trace) == std::vector<std::string>{"a2", "b"});
}

TEST_CASE("system_layers: stress override growth, removal, and mid-tick retirement under ASan") {
    PhaseScheduler s;
    constexpr usize kSys = 128u;
    constexpr usize kExtra = 64u;
    std::vector<StrID> ids;
    std::vector<u32> base_h(kSys, 0u);
    std::vector<u32> ovr_h(kSys, 0u);
    for (usize i = 0u; i < kSys; ++i) {
        const std::string sn = "stress.sys." + std::to_string(i);
        const std::string on = "owner.init." + std::to_string(i);
        const StrID sid{StrView{sn}};
        const StrID oid{StrView{on}};
        ids.push_back(sid);
        auto p1 = std::make_shared<std::string>("b" + std::to_string(i));
        auto p2 = std::make_shared<std::string>("o" + std::to_string(i));
        REQUIRE(s.TryRegisterSystem(
            SimPhase::Sim, sid,
            [&, i, p1](f64) {
                CHECK(!p1->empty());
                ++base_h[i];
            },
            static_cast<i32>(i)));
        REQUIRE(s.SetOverride(
            sid, oid, 10u,
            [&, i, p2](f64) {
                CHECK(!p2->empty());
                ++ovr_h[i];
            },
            true));
    }
    u32 win = 0u;
    for (usize k = 0u; k < kExtra; ++k) {
        const std::string on = "owner.extra." + std::to_string(k);
        auto cap = std::make_shared<std::vector<int>>(16u, static_cast<int>(k));
        REQUIRE(s.SetOverride(
            ids[0], StrID{StrView{on}}, 20u + k,
            [&, k, cap](f64) {
                CHECK(cap->front() == static_cast<int>(k));
                ++win;
            },
            true));
    }
    for (usize i = 1u; i < kSys; i += 2u)
        CHECK(s.RemoveOverride(ids[i], StrID{StrView{"owner.init." + std::to_string(i)}}));
    for (usize k = 0u; k < kExtra; k += 2u)
        CHECK(s.RemoveOverride(ids[0], StrID{StrView{"owner.extra." + std::to_string(k)}}));

    s.Tick(1.0 / 60.0);
    CHECK((win == 1u && base_h[0] == 0u));
    for (usize i = 1u; i < kSys; ++i) CHECK((base_h[i] == (i % 2u) && ovr_h[i] == 1u - (i % 2u)));

    // Mid-tick retirement + exception safety in FinishTick.
    const StrID s_self = "retire.self"_id;
    const StrID s_vic = "retire.vic"_id;
    const StrID s_sh = "retire.sh"_id;
    const StrID ol = "r.lo"_id;
    const StrID oh = "r.hi"_id;
    u32 self_r = 0u;
    u32 vic_r = 0u;
    u32 sh_hi = 0u;
    u32 sh_base = 0u;
    REQUIRE(s.TryRegisterSystem(SimPhase::PostSim, s_self, [&](f64) { ++self_r; }, 1));
    REQUIRE(s.SetOverride(
        s_self, oh, 100u,
        [&, k = std::make_shared<std::string>("ok")](f64) {
            ++self_r;
            s.RetireOverride(s_self, oh);
            s.RetireOverride(s_sh, ol);
            s.RetireSystem(s_vic);
            CHECK(*k == "ok");
        },
        true));
    REQUIRE(s.TryRegisterSystem(SimPhase::PostSim, s_vic, [&](f64) { ++vic_r; }, 2));
    REQUIRE(s.TryRegisterSystem(SimPhase::PostSim, s_sh, [&](f64) { ++sh_base; }, 3));
    REQUIRE(s.SetOverride(s_sh, ol, 10u, [](f64) {}, true));
    REQUIRE(s.SetOverride(
        s_sh, oh, 50u,
        [&, k = std::make_shared<std::string>("hi")](f64) {
            CHECK(*k == "hi");
            ++sh_hi;
        },
        true));

    s.Tick(1.0 / 60.0);
    CHECK((self_r == 1u && vic_r == 0u && sh_hi == 1u && sh_base == 0u && !s.HasSystem(s_vic)));
    s.Tick(1.0 / 60.0);
    CHECK((self_r == 2u && sh_hi == 2u && sh_base == 0u));

    const StrID s_thr = "retire.thr"_id;
    REQUIRE(s.TryRegisterSystem(
        SimPhase::PreSim, s_thr,
        [&](f64) {
            s.RetireSystem(s_thr);
            throw std::runtime_error("boom");
        },
        0));
    CHECK_THROWS_AS(s.Tick(1.0 / 60.0), std::runtime_error);
    CHECK((!s.Dispatching() && !s.HasSystem(s_thr)));
    s.Tick(1.0 / 60.0);
    CHECK(sh_hi == 3u);
}

} // namespace
