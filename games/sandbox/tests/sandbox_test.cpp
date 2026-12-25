#include <engine/core/asset_store.hpp>
#include <engine/core/fs/directory_mount.hpp>
#include <engine/core/jobs/jobs.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/async_vfs.hpp>
#include <engine/modding/pack_planner.hpp>
#include <engine/sim/game_host.hpp>
#include <engine/sim/host_bridge.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/world.hpp>

#include <array>
#include <atomic>
#include <cstdlib>
#include <doctest/doctest.h>
#include <new>
#include <string>
#include <vector>

#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
namespace {
thread_local bool g_count_allocs = false;
std::atomic<core::u64> g_alloc_count{0u};
} // namespace

  #if defined(__GNUC__) || defined(__clang__)
    #define SANDBOX_TEST_NOINLINE __attribute__((noinline))
  #else
    #define SANDBOX_TEST_NOINLINE
  #endif

SANDBOX_TEST_NOINLINE void* operator new(core::usize size) {
    if (g_count_allocs) {
        g_alloc_count.fetch_add(1u, std::memory_order_relaxed);
    }
    void* ptr = std::malloc(size == 0u ? 1u : size);
    if (ptr == nullptr) throw std::bad_alloc();
    return ptr;
}

SANDBOX_TEST_NOINLINE void operator delete(void* ptr) noexcept {
    std::free(ptr);
}

SANDBOX_TEST_NOINLINE void operator delete(void* ptr, core::usize) noexcept {
    std::free(ptr);
}
#endif

namespace {

using namespace core;

constexpr u64 kTestRngSeed = 0x12345678ULL;
constexpr u32 kTestViewportWidth = 1280u;
constexpr u32 kTestViewportHeight = 720u;
constexpr f64 kFixed60HzDt = 1.0 / 60.0;
constexpr f32 kMoveRightInput = 0.75f;
constexpr u32 kOneSecondTicks = 60u;
constexpr u32 kHalfSecondTicks = 30u;
constexpr u32 kPauseProbeTicks = 10u;
constexpr u32 kResumeProbeTicks = 5u;
constexpr u32 kWarmupTicks = 10u;
constexpr u32 kSteadyStateTicks = 120u;
constexpr u8 kCorruptByteMask = 0xFFu;
constexpr usize kMinExpectedQuads = 10u;
constexpr usize kExpectedHudCounters = 4u;
constexpr usize kExpectedPackPrototypes = 3u;

struct SandboxHarness {
    core::JobSystem jobs{1u};
    io::AsyncVFS vfs{jobs};
    core::AssetSystem assets{vfs};
    core::RNGHub rng{kTestRngSeed};
    sim::SimWorld world{};
    sim::GameHost host{world, &jobs, &assets, &core::GlobalInterner(), &rng};

    SandboxHarness() {
        auto& bridge = world.Registry().ctx().emplace<sim::HostBridge>();
        bridge.width = kTestViewportWidth;
        bridge.height = kTestViewportHeight;
    }

    ~SandboxHarness() {
        if (host.IsLoaded()) host.Unload();
    }

    bool Load() { return host.LoadDynamic(SANDBOX_GAME_LIB_PATH); }

    void StepFrames(u32 count, f64 dt = kFixed60HzDt) {
        for (u32 i = 0u; i < count; ++i) {
            world.BeginFrame(dt);
            host.Tick(dt);
            host.RenderExtract(1.0);
            world.EndFrame();
        }
    }
};

} // namespace

TEST_CASE("sandbox: loads pure C11 GameModuleApi v1.1 and runs deterministic 60 Hz sim") {
    SandboxHarness a;
    SandboxHarness b;
    REQUIRE(a.Load());
    REQUIRE(b.Load());

    const auto* api = a.host.ModuleApi();
    REQUIRE(api != nullptr);
    CHECK(StrView{api->game_id} == "sandbox");
    CHECK(contract::ModuleSupportsReloadMods(api));
    CHECK(contract::ModuleSupportsQueryDomainJson(api));
    CHECK(contract::ModuleSupportsExecDevCommand(api));

    a.world.Registry().ctx().get<sim::HostBridge>().input.move_x = kMoveRightInput;
    b.world.Registry().ctx().get<sim::HostBridge>().input.move_x = kMoveRightInput;

    a.StepFrames(kOneSecondTicks);
    b.StepFrames(kOneSecondTicks);

    Str json_a;
    Str json_b;
    REQUIRE(a.host.QueryDomainJson("world", json_a));
    REQUIRE(b.host.QueryDomainJson("world", json_b));
    CHECK(json_a == json_b);
    CHECK(json_a.find(R"("game":"sandbox")") != Str::npos);
    CHECK(json_a.find(R"("tick":60)") != Str::npos);

    const auto& frame = a.world.Registry().ctx().get<sim::HostBridge>().frame;
    CHECK(frame.quads.size() >= kMinExpectedQuads);
    CHECK(frame.counters.size() == kExpectedHudCounters);
}

TEST_CASE("sandbox: F5 snapshot hot-reload preserves state and rejects corrupt snapshots") {
    SandboxHarness harness;
    REQUIRE(harness.Load());

    harness.world.Registry().ctx().get<sim::HostBridge>().input.move_x = -0.5f;
    harness.world.Registry().ctx().get<sim::HostBridge>().input.move_y = 0.5f;
    harness.StepFrames(kHalfSecondTicks);

    Str reply;
    REQUIRE(harness.host.ExecDevCommand("add_score 42", reply));
    CHECK(reply.find("score=") != Str::npos);

    Str before_world;
    REQUIRE(harness.host.QueryDomainJson("world", before_world));

    u32 schema = 0u;
    std::vector<byte> snapshot;
    REQUIRE(harness.host.SaveModuleState(schema, snapshot));
    CHECK(schema == 1u);
    CHECK(!snapshot.empty());

    // Corrupt a payload byte and verify checksum rejection.
    std::vector<byte> corrupt = snapshot;
    corrupt.back() = static_cast<byte>(static_cast<u8>(corrupt.back()) ^ kCorruptByteMask);
    CHECK_FALSE(harness.host.RestoreModuleState(schema, corrupt));

    // Full dynamic reload (F5 path) preserves exact world state.
    REQUIRE(harness.host.ReloadDynamic(SANDBOX_GAME_LIB_PATH));

    Str after_world;
    REQUIRE(harness.host.QueryDomainJson("world", after_world));
    CHECK(after_world == before_world);

    Str stats;
    REQUIRE(harness.host.QueryDomainJson("stats", stats));
    CHECK(stats.find(R"("hot_reloads":)") != Str::npos);
}

TEST_CASE("sandbox: live query_domain_json, exec_dev_command, and reload_mods") {
    SandboxHarness harness;
    REQUIRE(harness.Load());

    Str entities;
    REQUIRE(harness.host.QueryDomainJson("entities", entities));
    CHECK(entities.find(R"("role":"player")") != Str::npos);
    CHECK(entities.find(R"("role":"drone")") != Str::npos);
    CHECK(entities.find(R"("role":"orb")") != Str::npos);

    Str unknown;
    CHECK_FALSE(harness.host.QueryDomainJson("nonexistent_domain", unknown));

    Str reply;
    REQUIRE(harness.host.ExecDevCommand("help", reply));
    CHECK(reply.find("spawn_orb") != Str::npos);

    REQUIRE(harness.host.ExecDevCommand("pause", reply));
    CHECK(reply == "ok: paused");
    harness.StepFrames(kPauseProbeTicks);
    REQUIRE(harness.host.ExecDevCommand("status", reply));
    CHECK(reply.find("tick=0") != Str::npos);

    REQUIRE(harness.host.ExecDevCommand("resume", reply));
    harness.StepFrames(kResumeProbeTicks);
    REQUIRE(harness.host.ExecDevCommand("status", reply));
    CHECK(reply.find("tick=5") != Str::npos);

    REQUIRE(harness.host.ExecDevCommand("set_speed 1.25", reply));
    CHECK(reply == "ok: speed=1.2500");

    REQUIRE(harness.host.ExecDevCommand("spawn_orb 0.25 0.75", reply));
    CHECK(reply == "ok: orb_count=7");

    CHECK_FALSE(harness.host.ExecDevCommand("unknown_verb", reply));

    const std::array<StrView, 1> mods{SANDBOX_PACK_DIR};
    CHECK(harness.host.ReloadMods(mods));

    Str stats;
    REQUIRE(harness.host.QueryDomainJson("stats", stats));
    CHECK(stats.find(R"("mod_reloads":1)") != Str::npos);
}

TEST_CASE("sandbox: Stage 1 data.luau and Stage 2 control.luau pack execute cleanly") {
    const auto mount = platform::MakeDirectoryMount(core::PathFromUtf8(SANDBOX_PACK_DIR));
    REQUIRE(mount.has_value());

    constexpr usize kMaxBytes = 1u << 20;
    const auto manifest = io::ReadText(**mount, "pack.toml", kMaxBytes);
    REQUIRE(manifest.has_value());
    const auto parsed = modding::PackPlanner::ParseManifestToml(*manifest);
    REQUIRE(parsed.has_value());
    CHECK(parsed->id == "sandbox.base");
    CHECK(parsed->kind == modding::PackKind::TotalConversion);

    sim::SimWorld world;
    constexpr sim::LuauQuotas kQuotas{};
    sim::LuauHost luau(world, kQuotas);

    std::array<sim::ModScriptSet, 1> ordered{};
    ordered[0].mod_id = parsed->id;
    auto data_script = modding::PackPlanner::FindPackScript(**mount, "data", kQuotas.max_script_bytes);
    auto control_script = modding::PackPlanner::FindPackScript(**mount, "control", kQuotas.max_script_bytes);
    REQUIRE(data_script.has_value());
    REQUIRE(control_script.has_value());
    ordered[0].data_luau = std::move(*data_script);
    ordered[0].control_luau = std::move(*control_script);

    REQUIRE(luau.RunStage1Data(ordered).has_value());
    CHECK(luau.Prototypes().TotalCount() == kExpectedPackPrototypes);
    luau.Prototypes().Freeze();
    REQUIRE(luau.RunStage2Control(ordered).has_value());
}

#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
TEST_CASE("sandbox: zero steady-state heap allocations across 60 Hz ticks and render extract") {
    SandboxHarness harness;
    REQUIRE(harness.Load());

    // Warmup to populate all host buffers and pools.
    harness.StepFrames(kWarmupTicks);

    g_alloc_count.store(0u, std::memory_order_relaxed);
    g_count_allocs = true;
    harness.StepFrames(kSteadyStateTicks);
    g_count_allocs = false;

    CHECK(g_alloc_count.load(std::memory_order_relaxed) == 0u);
}
#endif
