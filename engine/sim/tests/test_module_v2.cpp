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

// Rev2 reorders fields and adds a new `combo` field inside its own private EnTT registry!
struct UnitCounters {
    int64_t sp = 0;
    int64_t combo = 0;
    int64_t hp = 0;
};

struct InternalPing {
    int32_t amount = 0;
};

struct ModuleInstance {
    const EngineServices* services = nullptr;
    entt::registry registry{};
    entt::dispatcher dispatcher{};
    std::vector<entt::entity> entities;
    int64_t score = 0;
    uint32_t ticks = 0;
    int32_t multiplier = 2;
    EngineEventSubHandle ping_sub = 0;
    EngineEventSubHandle query_sub = 0;

    void on_internal_ping(const InternalPing& ev) {
        score += static_cast<int64_t>(ev.amount) * 100 * multiplier;
        if (services != nullptr && services->emit_event != nullptr) {
            const PongPod pong{2u, score, ticks, multiplier};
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
        rep.first_combo = first.combo;
        rep.last_hp = last.hp;
        rep.last_sp = last.sp;
        rep.last_combo = last.combo;
    }
    g_mod->services->trigger_event(g_mod->services->host, kEventStatsReportId, &rep, sizeof(rep));
}

bool mod_on_load(const EngineServices* services, bool) {
    if (!engine_validate_services_abi(services)) return false;

    if (services->log_write != nullptr) {
        services->log_write(ENGINE_LOG_CHANNEL_BATTLE, ENGINE_LOG_LEVEL_INFO, __FILE__, static_cast<uint32_t>(__LINE__),
                            "test_module_v2 loaded");
    }

    g_mod = std::make_unique<ModuleInstance>();
    g_mod->services = services;
    g_mod->dispatcher.sink<InternalPing>().connect<&ModuleInstance::on_internal_ping>(*g_mod);
    g_mod->ping_sub = services->subscribe_event(services->host, kEventPingId, &cb_on_ping, nullptr);
    g_mod->query_sub = services->subscribe_event(services->host, kEventQueryStatsId, &cb_on_query_stats, nullptr);
    return true;
}

void mod_on_unload(const EngineServices* services, bool) {
    if (services != nullptr && services->log_write != nullptr) {
        services->log_write(ENGINE_LOG_CHANNEL_BATTLE, ENGINE_LOG_LEVEL_INFO, __FILE__, static_cast<uint32_t>(__LINE__),
                            "test_module_v2 unloading");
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
    g_mod->score += 10 * g_mod->multiplier;
    for (const entt::entity e : g_mod->entities) {
        g_mod->registry.get<UnitCounters>(e).combo += 5;
    }
}

bool mod_serialize_state(const EngineServices*, const EngineStateWriter* writer) {
    if (!g_mod || writer == nullptr || writer->write == nullptr) return false;
    SnapshotRev2 snap{};
    snap.magic = kStateMagic;
    snap.entity_count = static_cast<uint32_t>(g_mod->entities.size());
    snap.score = g_mod->score;
    snap.ticks = g_mod->ticks;
    snap.multiplier = g_mod->multiplier;
    for (uint32_t i = 0; i < snap.entity_count && i < kUnitCount; ++i) {
        const auto& c = g_mod->registry.get<UnitCounters>(g_mod->entities[i]);
        snap.units[i] = UnitRecordRev2{c.sp, c.combo, c.hp};
    }
    return writer->write(writer->ctx, 2u, &snap, sizeof(snap));
}

bool mod_deserialize_state(const EngineServices* services, const EngineStateView* state) {
    if (!g_mod || state == nullptr || state->data == nullptr) return false;
    if (state->schema_version == 1u && state->size == sizeof(SnapshotRev1)) {
        SnapshotRev1 prev{};
        std::memcpy(&prev, state->data, sizeof(prev));
        if (prev.magic != kStateMagic || prev.entity_count > kUnitCount) return false;
        g_mod->score = prev.score;
        g_mod->ticks = prev.ticks;
        g_mod->multiplier = 3; // Migrated rev1 -> rev2 with upgraded multiplier
        g_mod->registry.clear();
        g_mod->entities.clear();
        g_mod->entities.reserve(prev.entity_count);
        for (uint32_t i = 0; i < prev.entity_count; ++i) {
            const entt::entity e = g_mod->registry.create();
            g_mod->registry.emplace<UnitCounters>(e, UnitCounters{prev.units[i].sp, 0, prev.units[i].hp});
            g_mod->entities.push_back(e);
        }
        if (services != nullptr && services->log_write != nullptr) {
            services->log_write(ENGINE_LOG_CHANNEL_HOTRELOAD, ENGINE_LOG_LEVEL_INFO, __FILE__,
                                static_cast<uint32_t>(__LINE__), "migrated module state rev1 -> rev2");
        }
        return true;
    }
    if (state->schema_version == 2u && state->size == sizeof(SnapshotRev2)) {
        SnapshotRev2 cur{};
        std::memcpy(&cur, state->data, sizeof(cur));
        if (cur.magic != kStateMagic || cur.entity_count > kUnitCount) return false;
        g_mod->score = cur.score;
        g_mod->ticks = cur.ticks;
        g_mod->multiplier = cur.multiplier;
        g_mod->registry.clear();
        g_mod->entities.clear();
        g_mod->entities.reserve(cur.entity_count);
        for (uint32_t i = 0; i < cur.entity_count; ++i) {
            const entt::entity e = g_mod->registry.create();
            g_mod->registry.emplace<UnitCounters>(e,
                                                  UnitCounters{cur.units[i].sp, cur.units[i].combo, cur.units[i].hp});
            g_mod->entities.push_back(e);
        }
        return true;
    }
    return false;
}

const GameModuleApi kModuleApi{
    ENGINE_CONTRACT_ABI_VERSION,
    static_cast<uint32_t>(sizeof(GameModuleApi)),
    2u,
    ENGINE_GAME_MODULE_FLAG_HOT_RELOADABLE | ENGINE_GAME_MODULE_FLAG_STATE_HANDOVER,
    "contract.module.rev2",
    "2.0.0",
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
