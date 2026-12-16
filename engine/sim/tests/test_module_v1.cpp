#include <engine/sim/game_api_abi.h>

#include "test_module_shared.hpp"

#include <cstdint>
#include <cstring>
#include <entt/entity/registry.hpp>
#include <entt/signal/dispatcher.hpp>
#include <memory>
#include <vector>

static_assert(sizeof(entt::id_type) == sizeof(std::uint64_t), "flat C ABI modules must share 64-bit ENTT_ID_TYPE");
#if !defined(ENTT_USE_ATOMIC)
  #error "flat C ABI modules must share ENTT_USE_ATOMIC"
#endif

namespace {

using namespace test_contract;

struct UnitCounters {
    uint32_t index = 0;
    int64_t hp = 0;
    int64_t sp = 0;
};

// Module-local internal event dispatched strictly on this module's OWN entt::dispatcher.
struct InternalPing {
    int32_t amount = 0;
};

struct ModuleInstance {
    const EngineServices* services = nullptr;
    entt::registry registry{};
    entt::dispatcher dispatcher{};
    std::vector<entt::entity> entities;
    int64_t score = 100;
    uint32_t ticks = 0;
    EngineEventSubHandle ping_sub = 0;
    EngineEventSubHandle query_sub = 0;

    void on_internal_ping(const InternalPing& ev) {
        score += static_cast<int64_t>(ev.amount) * 10;
        if (services != nullptr && services->emit_event != nullptr) {
            const PongPod pong{1u, score, ticks, 1};
            services->emit_event(services->host, kEventPongId, &pong, sizeof(pong));
        }
    }
};

std::unique_ptr<ModuleInstance> g_mod;

void cb_on_ping(uint64_t event_type_id, const void* payload, size_t payload_size, void*) {
    if (!g_mod || event_type_id != kEventPingId || payload == nullptr || payload_size != sizeof(PingPod)) return;
    PingPod pod{};
    std::memcpy(&pod, payload, sizeof(pod));
    g_mod->dispatcher.trigger<InternalPing>(InternalPing{pod.amount});
}

void cb_on_query_stats(uint64_t event_type_id, const void*, size_t, void*) {
    if (!g_mod || event_type_id != kEventQueryStatsId) return;
    StatsReportPod rep{};
    rep.entity_count = static_cast<uint32_t>(g_mod->entities.size());
    if (!g_mod->entities.empty()) {
        const auto& first = g_mod->registry.get<UnitCounters>(g_mod->entities.front());
        const auto& last = g_mod->registry.get<UnitCounters>(g_mod->entities.back());
        rep.first_hp = first.hp;
        rep.first_sp = first.sp;
        rep.first_combo = 0;
        rep.last_hp = last.hp;
        rep.last_sp = last.sp;
        rep.last_combo = 0;
    }
    g_mod->services->trigger_event(g_mod->services->host, kEventStatsReportId, &rep, sizeof(rep));
}

bool mod_on_load(const EngineServices* services, bool is_reload) {
    if (!engine_validate_services_abi(services)) return false;

    // Exercise 5-tier frame/scene/TLSF allocators + telemetry strictly through flat C EngineServices.
    if (services->frame_alloc(services->host, 128u, 16u) == nullptr) return false;
    if (services->scene_alloc(services->host, 256u, 32u) == nullptr) return false;
    void* blk = services->tlsf_alloc(services->host, 512u, 64u);
    if (blk == nullptr) return false;
    std::memset(blk, 0x11, 512u);
    services->tlsf_free(services->host, blk);

    EngineMemoryTelemetry tel{};
    if (!services->memory_telemetry(services->host, &tel) || tel.tlsf_capacity == 0u) return false;

    if (services->log_write != nullptr) {
        services->log_write(ENGINE_LOG_CHANNEL_GAME, ENGINE_LOG_LEVEL_INFO, __FILE__, static_cast<uint32_t>(__LINE__),
                            "test_module_v1 loaded");
    }

    g_mod = std::make_unique<ModuleInstance>();
    g_mod->services = services;
    g_mod->dispatcher.sink<InternalPing>().connect<&ModuleInstance::on_internal_ping>(*g_mod);
    g_mod->ping_sub = services->subscribe_event(services->host, kEventPingId, &cb_on_ping, nullptr);
    g_mod->query_sub = services->subscribe_event(services->host, kEventQueryStatsId, &cb_on_query_stats, nullptr);

    if (!is_reload) {
        g_mod->entities.reserve(kUnitCount);
        for (uint32_t i = 0; i < kUnitCount; ++i) {
            const entt::entity e = g_mod->registry.create();
            g_mod->registry.emplace<UnitCounters>(
                e, UnitCounters{i, 50 + static_cast<int64_t>(i), 20 + static_cast<int64_t>(i)});
            g_mod->entities.push_back(e);
        }
    }
    return true;
}

void mod_on_unload(const EngineServices* services, bool) {
    if (services != nullptr && services->log_write != nullptr) {
        services->log_write(ENGINE_LOG_CHANNEL_GAME, ENGINE_LOG_LEVEL_INFO, __FILE__, static_cast<uint32_t>(__LINE__),
                            "test_module_v1 unloading");
    }
    if (g_mod && services != nullptr && services->unsubscribe_event != nullptr) {
        services->unsubscribe_event(services->host, g_mod->ping_sub);
        services->unsubscribe_event(services->host, g_mod->query_sub);
    }
    g_mod.reset();
}

void mod_on_tick(const EngineServices*, double) {
    if (!g_mod) return;
    ++g_mod->ticks;
    g_mod->score += 5;
    for (const entt::entity e : g_mod->entities) {
        g_mod->registry.get<UnitCounters>(e).hp += 2;
    }
}

bool mod_serialize_state(const EngineServices*, const EngineStateWriter* writer) {
    if (!g_mod || writer == nullptr || writer->write == nullptr) return false;
    SnapshotRev1 snap{};
    snap.magic = kStateMagic;
    snap.entity_count = static_cast<uint32_t>(g_mod->entities.size());
    snap.score = g_mod->score;
    snap.ticks = g_mod->ticks;
    for (uint32_t i = 0; i < snap.entity_count && i < kUnitCount; ++i) {
        const auto& c = g_mod->registry.get<UnitCounters>(g_mod->entities[i]);
        snap.units[i] = UnitRecordRev1{c.hp, c.sp};
    }
    return writer->write(writer->ctx, 1u, &snap, sizeof(snap));
}

bool mod_deserialize_state(const EngineServices*, const EngineStateView* state) {
    if (!g_mod || state == nullptr || state->data == nullptr || state->schema_version != 1u ||
        state->size != sizeof(SnapshotRev1)) {
        return false;
    }
    SnapshotRev1 snap{};
    std::memcpy(&snap, state->data, sizeof(snap));
    if (snap.magic != kStateMagic || snap.entity_count > kUnitCount) return false;
    g_mod->score = snap.score;
    g_mod->ticks = snap.ticks;
    g_mod->registry.clear();
    g_mod->entities.clear();
    g_mod->entities.reserve(snap.entity_count);
    for (uint32_t i = 0; i < snap.entity_count; ++i) {
        const entt::entity e = g_mod->registry.create();
        g_mod->registry.emplace<UnitCounters>(e, UnitCounters{i, snap.units[i].hp, snap.units[i].sp});
        g_mod->entities.push_back(e);
    }
    return true;
}

const GameModuleApi kModuleApi{
    ENGINE_CONTRACT_ABI_VERSION,
    static_cast<uint32_t>(sizeof(GameModuleApi)),
    1u,
    ENGINE_GAME_MODULE_FLAG_HOT_RELOADABLE | ENGINE_GAME_MODULE_FLAG_STATE_HANDOVER,
    "contract.module.rev1",
    "1.0.0",
    &mod_on_load,
    nullptr,
    &mod_on_unload,
    &mod_on_tick,
    nullptr,
    &mod_serialize_state,
    &mod_deserialize_state,
};

} // namespace

extern "C" {
#if defined(__GNUC__) || defined(__clang__)
__attribute__((visibility("default")))
#endif
const GameModuleApi*
engine_game_module_get_api(void) {
    return &kModuleApi;
}
}
