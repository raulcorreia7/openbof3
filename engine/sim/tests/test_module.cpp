#define ENGINE_IMPLEMENT_GAME_MODULE
#include <engine/core/scalars.hpp>

#include "test_module_shared.hpp"

#include <cstring>
#include <memory>
#include <sdk/game_api.h>
#include <vector>

#ifndef TEST_MODULE_REV
  #error "TEST_MODULE_REV must be defined as 1 or 2"
#endif

namespace {

using namespace test_contract;

struct UnitCounters {
#if TEST_MODULE_REV == 1
    u32 index = 0;
    i64 hp = 0;
    i64 sp = 0;
#else
    // Rev2 reorders fields and adds a new `combo` field inside its own private storage.
    i64 sp = 0;
    i64 combo = 0;
    i64 hp = 0;
#endif
};

struct ModuleInstance {
    const EngineServices* services = nullptr;
    std::vector<UnitCounters> units;
#if TEST_MODULE_REV == 1
    i64 score = 100;
#else
    i64 score = 0;
#endif
    u32 ticks = 0;
#if TEST_MODULE_REV == 1
    bool fail_next_serialize = false;
    EngineEventSubHandle fail_ser_sub = 0;
#else
    i32 multiplier = 2;
#endif
    EngineEventSubHandle ping_sub = 0;
    EngineEventSubHandle query_sub = 0;
};

std::unique_ptr<ModuleInstance> g_mod;

void LogMsg(const EngineServices* services, core::u8 ch, u32 line, const char* msg) {
    if (services != nullptr && services->log_write != nullptr) {
        services->log_write(ch, ENGINE_LOG_LEVEL_INFO, __FILE__, line, msg);
    }
}

void CbOnPing(u64 event_type_id, const void* payload, usize payload_size, void*) {
    if (!g_mod || event_type_id != kEventPingId || payload == nullptr || payload_size != sizeof(PingPod)) return;
    PingPod pod{};
    std::memcpy(&pod, payload, sizeof(pod));
#if TEST_MODULE_REV == 1
    g_mod->score += static_cast<i64>(pod.amount) * 10;
    const PongPod pong{1u, g_mod->score, g_mod->ticks, 1};
#else
    g_mod->score += static_cast<i64>(pod.amount) * 100 * g_mod->multiplier;
    const PongPod pong{2u, g_mod->score, g_mod->ticks, g_mod->multiplier};
#endif
    if (g_mod->services != nullptr && g_mod->services->emit_event != nullptr) {
        g_mod->services->emit_event(g_mod->services->host, kEventPongId, &pong, sizeof(pong));
    }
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
        rep.last_hp = last.hp;
        rep.last_sp = last.sp;
#if TEST_MODULE_REV == 2
        rep.first_combo = first.combo;
        rep.last_combo = last.combo;
#endif
    }
    g_mod->services->trigger_event(g_mod->services->host, kEventStatsReportId, &rep, sizeof(rep));
}

#if TEST_MODULE_REV == 1
void CbOnFailNextSerialize(u64 event_type_id, const void*, usize, void*) {
    if (g_mod && event_type_id == kEventFailNextSerializeId) g_mod->fail_next_serialize = true;
}
#endif

bool ModOnLoad(const EngineServices* services, bool is_reload) {
    if (!engine_validate_services_abi(services)) return false;
#if TEST_MODULE_REV == 1
    if (!engine_supports_draw_meta(services)) return false;
    // Exercise 5-tier frame/scene/TLSF allocators + telemetry strictly through flat C EngineServices.
    if (services->frame_alloc(services->host, 128u, 16u) == nullptr) return false;
    if (services->scene_alloc(services->host, 256u, 32u) == nullptr) return false;
    void* blk = services->tlsf_alloc(services->host, 512u, 64u);
    if (blk == nullptr) return false;
    std::memset(blk, 0x11, 512u);
    services->tlsf_free(services->host, blk);
    EngineMemoryTelemetry tel{};
    if (!services->memory_telemetry(services->host, &tel) || tel.frame_used == 0u) return false;
    LogMsg(services, ENGINE_LOG_CHANNEL_GAME, static_cast<u32>(__LINE__), "test_module_v1 loaded");
#else
    (void)is_reload;
    LogMsg(services, ENGINE_LOG_CHANNEL_BATTLE, static_cast<u32>(__LINE__), "test_module_v2 loaded");
#endif
    g_mod = std::make_unique<ModuleInstance>();
    g_mod->services = services;
    g_mod->ping_sub = services->subscribe_event(services->host, kEventPingId, &CbOnPing, nullptr);
    g_mod->query_sub = services->subscribe_event(services->host, kEventQueryStatsId, &CbOnQueryStats, nullptr);
#if TEST_MODULE_REV == 1
    g_mod->fail_ser_sub =
        services->subscribe_event(services->host, kEventFailNextSerializeId, &CbOnFailNextSerialize, nullptr);
    if (!is_reload) {
        g_mod->units.reserve(kUnitCount);
        for (u32 i = 0; i < kUnitCount; ++i) {
            g_mod->units.push_back(UnitCounters{i, 50 + static_cast<i64>(i), 20 + static_cast<i64>(i)});
        }
    }
#endif
    return true;
}

void ModOnUnload(const EngineServices* services, bool) {
#if TEST_MODULE_REV == 1
    LogMsg(services, ENGINE_LOG_CHANNEL_GAME, static_cast<u32>(__LINE__), "test_module_v1 unloading");
#else
    LogMsg(services, ENGINE_LOG_CHANNEL_BATTLE, static_cast<u32>(__LINE__), "test_module_v2 unloading");
#endif
    if (g_mod && services != nullptr && services->unsubscribe_event != nullptr) {
        services->unsubscribe_event(services->host, g_mod->ping_sub);
        services->unsubscribe_event(services->host, g_mod->query_sub);
#if TEST_MODULE_REV == 1
        services->unsubscribe_event(services->host, g_mod->fail_ser_sub);
#endif
    }
    g_mod.reset();
}

void ModOnTick(const EngineServices*, double) {
    if (!g_mod) return;
    ++g_mod->ticks;
#if TEST_MODULE_REV == 1
    g_mod->score += 5;
    for (auto& u : g_mod->units) u.hp += 2;
#else
    g_mod->score += 10 * g_mod->multiplier;
    for (auto& u : g_mod->units) u.combo += 5;
#endif
}

bool ModSerializeState(const EngineServices*, const EngineStateWriter* writer) {
    if (!g_mod || writer == nullptr || writer->write == nullptr) return false;
#if TEST_MODULE_REV == 1
    if (g_mod->fail_next_serialize) {
        g_mod->fail_next_serialize = false;
        return false;
    }
    SnapshotRev1 snap{kStateMagic, static_cast<u32>(g_mod->units.size()), g_mod->score, g_mod->ticks, {}};
    for (u32 i = 0; i < snap.entity_count && i < kUnitCount; ++i) {
        snap.units[i] = UnitRecordRev1{g_mod->units[i].hp, g_mod->units[i].sp};
    }
    return writer->write(writer->ctx, 1u, &snap, sizeof(snap));
#else
    SnapshotRev2 snap{kStateMagic, static_cast<u32>(g_mod->units.size()), g_mod->score, g_mod->ticks, g_mod->multiplier,
                      {}};
    for (u32 i = 0; i < snap.entity_count && i < kUnitCount; ++i) {
        snap.units[i] = UnitRecordRev2{g_mod->units[i].sp, g_mod->units[i].combo, g_mod->units[i].hp};
    }
    return writer->write(writer->ctx, 2u, &snap, sizeof(snap));
#endif
}

bool ModDeserializeState(const EngineServices* services, const EngineStateView* state) {
    if (!g_mod || state == nullptr || state->data == nullptr) return false;
    if (state->schema_version == 1u && state->size == sizeof(SnapshotRev1)) {
        SnapshotRev1 snap{};
        std::memcpy(&snap, state->data, sizeof(snap));
        if (snap.magic != kStateMagic || snap.entity_count > kUnitCount) return false;
        g_mod->score = snap.score;
        g_mod->ticks = snap.ticks;
        g_mod->units.clear();
        g_mod->units.reserve(snap.entity_count);
        for (u32 i = 0; i < snap.entity_count; ++i) {
#if TEST_MODULE_REV == 1
            g_mod->units.push_back(UnitCounters{i, snap.units[i].hp, snap.units[i].sp});
#else
            g_mod->units.push_back(UnitCounters{snap.units[i].sp, 0, snap.units[i].hp});
#endif
        }
#if TEST_MODULE_REV == 2
        g_mod->multiplier = 3;
        LogMsg(services, ENGINE_LOG_CHANNEL_HOTRELOAD, static_cast<u32>(__LINE__),
               "migrated module state rev1 -> rev2");
#else
        (void)services;
#endif
        return true;
    }
#if TEST_MODULE_REV == 2
    if (state->schema_version == 2u && state->size == sizeof(SnapshotRev2)) {
        SnapshotRev2 cur{};
        std::memcpy(&cur, state->data, sizeof(cur));
        if (cur.magic != kStateMagic || cur.entity_count > kUnitCount) return false;
        g_mod->score = cur.score;
        g_mod->ticks = cur.ticks;
        g_mod->multiplier = cur.multiplier;
        g_mod->units.clear();
        g_mod->units.reserve(cur.entity_count);
        for (u32 i = 0; i < cur.entity_count; ++i) {
            g_mod->units.push_back(UnitCounters{cur.units[i].sp, cur.units[i].combo, cur.units[i].hp});
        }
        return true;
    }
#endif
    return false;
}

const GameModuleApi kModuleApi{
    ENGINE_CONTRACT_ABI_VERSION,
    static_cast<u32>(sizeof(GameModuleApi)),
    static_cast<u32>(TEST_MODULE_REV),
    ENGINE_GAME_MODULE_FLAG_HOT_RELOADABLE | ENGINE_GAME_MODULE_FLAG_STATE_HANDOVER,
#if TEST_MODULE_REV == 1
    "contract.module.rev1",
    "1.0.0",
#else
    "contract.module.rev2",
    "2.0.0",
#endif
    &ModOnLoad,
    nullptr,
    &ModOnUnload,
    &ModOnTick,
    nullptr,
    &ModSerializeState,
    &ModDeserializeState,
};

#if TEST_MODULE_REV == 2
bool FailingRestoreOnLoad(const EngineServices* services, bool) {
    if (!engine_validate_services_abi(services)) return false;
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
    if (services->audio != nullptr) (void)services->audio->play_music(services->host, 9999u, 1.0f, true);
    if (services->ui != nullptr) (void)services->ui->show_screen(services->host, "corrupted_candidate_screen");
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
#endif

} // namespace

extern "C" {
ENGINE_GAME_MODULE_EXPORT const GameModuleApi* engine_game_module_get_api(void) {
    return &kModuleApi;
}

#if TEST_MODULE_REV == 2
ENGINE_GAME_MODULE_EXPORT
const GameModuleApi*
engine_game_module_get_failing_restore_api(void) { // NOLINT(readability-identifier-naming) -- C11 ABI test export
    return &kFailingRestoreApi;
}
#endif
}
