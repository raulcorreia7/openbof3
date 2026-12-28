#include <engine/core/scalars.hpp>
#include <engine/sim/game_api_abi.h>

#include "test_module_shared.hpp"

#include <cstring>
#include <memory>
#include <vector>

namespace {

using namespace test_contract;

// Rev2 reorders fields and adds a new `combo` field inside its own private storage.
struct UnitCounters {
    i64 sp = 0;
    i64 combo = 0;
    i64 hp = 0;
};

struct InternalPing {
    i32 amount = 0;
};

struct ModuleInstance {
    const EngineServices* services = nullptr;
    std::vector<UnitCounters> units;
    i64 score = 0;
    u32 ticks = 0;
    i32 multiplier = 2;
    EngineEventSubHandle ping_sub = 0;
    EngineEventSubHandle query_sub = 0;

    void OnInternalPing(const InternalPing& ev) {
        score += static_cast<i64>(ev.amount) * 100 * multiplier;
        if (services != nullptr && services->emit_event != nullptr) {
            const PongPod pong{2u, score, ticks, multiplier};
            services->emit_event(services->host, kEventPongId, &pong, sizeof(pong));
        }
    }
};

std::unique_ptr<ModuleInstance> g_mod;

void CbOnPing(u64 event_type_id, const void* payload, usize payload_size, void*) {
    if (!g_mod || event_type_id != kEventPingId || payload == nullptr || payload_size != sizeof(PingPod)) return;
    PingPod pod{};
    std::memcpy(&pod, payload, sizeof(pod));
    g_mod->OnInternalPing(InternalPing{pod.amount});
}

void CbOnQueryStats(u64 event_type_id, const void*, usize, void*) {
    if (!g_mod || event_type_id != kEventQueryStatsId) return;
    StatsReportPod rep{};
    rep.entity_count = static_cast<u32>(g_mod->units.size());
    if (!g_mod->units.empty()) {
        const auto& first = g_mod->units.front();
        const auto& last = g_mod->units.back();
        rep.first_hp = first.hp;
        rep.first_sp = first.sp;
        rep.first_combo = first.combo;
        rep.last_hp = last.hp;
        rep.last_sp = last.sp;
        rep.last_combo = last.combo;
    }
    g_mod->services->trigger_event(g_mod->services->host, kEventStatsReportId, &rep, sizeof(rep));
}

bool ModOnLoad(const EngineServices* services, bool) {
    if (!engine_validate_services_abi(services)) return false;

    if (services->log_write != nullptr) {
        services->log_write(ENGINE_LOG_CHANNEL_BATTLE, ENGINE_LOG_LEVEL_INFO, __FILE__, static_cast<u32>(__LINE__),
                            "test_module_v2 loaded");
    }

    g_mod = std::make_unique<ModuleInstance>();
    g_mod->services = services;
    g_mod->ping_sub = services->subscribe_event(services->host, kEventPingId, &CbOnPing, nullptr);
    g_mod->query_sub = services->subscribe_event(services->host, kEventQueryStatsId, &CbOnQueryStats, nullptr);
    return true;
}

void ModOnUnload(const EngineServices* services, bool) {
    if (services != nullptr && services->log_write != nullptr) {
        services->log_write(ENGINE_LOG_CHANNEL_BATTLE, ENGINE_LOG_LEVEL_INFO, __FILE__, static_cast<u32>(__LINE__),
                            "test_module_v2 unloading");
    }
    if (g_mod && services != nullptr && services->unsubscribe_event != nullptr) {
        services->unsubscribe_event(services->host, g_mod->ping_sub);
        services->unsubscribe_event(services->host, g_mod->query_sub);
    }
    g_mod.reset();
}

void ModOnTick(const EngineServices*, double) {
    if (!g_mod) return;
    ++g_mod->ticks;
    g_mod->score += 10 * g_mod->multiplier;
    for (auto& u : g_mod->units) {
        u.combo += 5;
    }
}

bool ModSerializeState(const EngineServices*, const EngineStateWriter* writer) {
    if (!g_mod || writer == nullptr || writer->write == nullptr) return false;
    SnapshotRev2 snap{};
    snap.magic = kStateMagic;
    snap.entity_count = static_cast<u32>(g_mod->units.size());
    snap.score = g_mod->score;
    snap.ticks = g_mod->ticks;
    snap.multiplier = g_mod->multiplier;
    for (u32 i = 0; i < snap.entity_count && i < kUnitCount; ++i) {
        const auto& c = g_mod->units[i];
        snap.units[i] = UnitRecordRev2{c.sp, c.combo, c.hp};
    }
    return writer->write(writer->ctx, 2u, &snap, sizeof(snap));
}

void ReplaceUnits(u32 count, auto&& make_unit) {
    g_mod->units.clear();
    g_mod->units.reserve(count);
    for (u32 i = 0; i < count; ++i) {
        g_mod->units.push_back(make_unit(i));
    }
}

bool DeserializeRev1(const EngineStateView& state, const EngineServices* services) {
    if (state.size != sizeof(SnapshotRev1)) return false;
    SnapshotRev1 prev{};
    std::memcpy(&prev, state.data, sizeof(prev));
    if (prev.magic != kStateMagic || prev.entity_count > kUnitCount) return false;
    g_mod->score = prev.score;
    g_mod->ticks = prev.ticks;
    g_mod->multiplier = 3; // Migrated rev1 -> rev2 with upgraded multiplier
    ReplaceUnits(prev.entity_count, [&](u32 i) { return UnitCounters{prev.units[i].sp, 0, prev.units[i].hp}; });
    if (services != nullptr && services->log_write != nullptr) {
        services->log_write(ENGINE_LOG_CHANNEL_HOTRELOAD, ENGINE_LOG_LEVEL_INFO, __FILE__, static_cast<u32>(__LINE__),
                            "migrated module state rev1 -> rev2");
    }
    return true;
}

bool DeserializeRev2(const EngineStateView& state) {
    if (state.size != sizeof(SnapshotRev2)) return false;
    SnapshotRev2 cur{};
    std::memcpy(&cur, state.data, sizeof(cur));
    if (cur.magic != kStateMagic || cur.entity_count > kUnitCount) return false;
    g_mod->score = cur.score;
    g_mod->ticks = cur.ticks;
    g_mod->multiplier = cur.multiplier;
    ReplaceUnits(cur.entity_count,
                 [&](u32 i) { return UnitCounters{cur.units[i].sp, cur.units[i].combo, cur.units[i].hp}; });
    return true;
}

bool ModDeserializeState(const EngineServices* services, const EngineStateView* state) {
    if (!g_mod || state == nullptr || state->data == nullptr) return false;
    if (state->schema_version == 1u) return DeserializeRev1(*state, services);
    if (state->schema_version == 2u) return DeserializeRev2(*state);
    return false;
}

const GameModuleApi kModuleApi{
    ENGINE_CONTRACT_ABI_VERSION,
    static_cast<u32>(sizeof(GameModuleApi)),
    2u,
    ENGINE_GAME_MODULE_FLAG_HOT_RELOADABLE | ENGINE_GAME_MODULE_FLAG_STATE_HANDOVER,
    "contract.module.rev2",
    "2.0.0",
    &ModOnLoad,
    nullptr,
    &ModOnUnload,
    &ModOnTick,
    nullptr,
    &ModSerializeState,
    &ModDeserializeState,
};

bool FailingRestoreOnLoad(const EngineServices* services, bool) {
    if (!engine_validate_services_abi(services)) return false;
    // Attempt to mutate render, audio, UI, and HUD during staging; must never leak to live bridge on failure.
    if (services->render != nullptr) {
        const EngineCamera bad_cam{{999.0f, 999.0f, 999.0f},
                                   {0.0f, 0.0f, 0.0f},
                                   {0.0f, 0.0f, 0.0f, 1.0f},
                                   99.0f,
                                   2.0f,
                                   0.1f,
                                   500.0f,
                                   77u,
                                   true};
        (void)services->render->set_camera(services->host, &bad_cam);
        static const u8 pixels[4] = {0xAAu, 0xBBu, 0xCCu, 0xFFu};
        const EngineTexture tex{9999u, 1u, 1u, pixels, sizeof(pixels), true};
        (void)services->render->upload_texture(services->host, &tex);
    }
    if (services->audio != nullptr) {
        (void)services->audio->play_music(services->host, 9999u, 1.0f, true);
    }
    if (services->ui != nullptr) {
        (void)services->ui->show_screen(services->host, "corrupted_candidate_screen");
    }
    if (services->submit_hud != nullptr) {
        EngineFrameHud hud{};
        hud.active_mode = "CORRUPTED_CANDIDATE";
        hud.status_banner = "SHOULD_NOT_LEAK";
        (void)services->submit_hud(services->host, &hud);
    }
    return true;
}

bool FailingRestoreDeserialize(const EngineServices*, const EngineStateView*) {
    return false;
}

const GameModuleApi kFailingRestoreApi{
    ENGINE_CONTRACT_ABI_VERSION,
    static_cast<u32>(sizeof(GameModuleApi)),
    2u,
    ENGINE_GAME_MODULE_FLAG_HOT_RELOADABLE | ENGINE_GAME_MODULE_FLAG_STATE_HANDOVER,
    "contract.module.rev2.fail_restore",
    "2.0.0",
    &FailingRestoreOnLoad,
    nullptr,
    &ModOnUnload,
    &ModOnTick,
    nullptr,
    &ModSerializeState,
    &FailingRestoreDeserialize,
};

} // namespace

extern "C" {
#if defined(__GNUC__) || defined(__clang__)
__attribute__((visibility("default")))
#endif
const GameModuleApi* engine_game_module_get_api(void) {
    return &kModuleApi;
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((visibility("default")))
#endif
const GameModuleApi*
engine_game_module_get_failing_restore_api(void) { // NOLINT(readability-identifier-naming) -- C11 ABI test export
    return &kFailingRestoreApi;
}
}
