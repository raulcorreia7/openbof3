#include <bof3/world.hpp>
#include <openbof/sdk/game_api.h>
#include <openbof/sdk/game_api.hpp>

#include <memory>
#include <new>
#include <vector>

namespace {

constexpr u32 kStateSchemaVersion = 1u;

struct InstanceSlot {
    bof3::Game* game = nullptr;
};

InstanceSlot* Slot(const EngineServices* services) noexcept {
    if (!engine_supports_play(services)) return nullptr;
    return static_cast<InstanceSlot*>(
        services->instance_storage(services->host, sizeof(InstanceSlot), alignof(InstanceSlot)));
}

bool ModuleLoad(const EngineServices* services, bool is_reload) {
    InstanceSlot* slot = Slot(services);
    if (slot == nullptr) return false;
    if (slot->game == nullptr) {
        slot->game = new (std::nothrow) bof3::Game();
        if (slot->game == nullptr) return false;
    }
    return slot->game->Load(services, is_reload);
}

void ModuleQuiesce(const EngineServices* services, bool is_reload) {
    if (InstanceSlot* slot = Slot(services); slot != nullptr && slot->game != nullptr) {
        slot->game->Quiesce(services, is_reload);
    }
}

void ModuleUnload(const EngineServices* services, bool is_reload) {
    InstanceSlot* slot = Slot(services);
    if (slot == nullptr || slot->game == nullptr) return;
    slot->game->Unload(services, is_reload);
    delete slot->game;
    slot->game = nullptr;
}

void ModuleTick(const EngineServices* services, f64 dt) {
    if (InstanceSlot* slot = Slot(services); slot != nullptr && slot->game != nullptr) {
        slot->game->Tick(services, dt);
    }
}

void ModuleRenderExtract(const EngineServices* services, f64 alpha) {
    if (InstanceSlot* slot = Slot(services); slot != nullptr && slot->game != nullptr) {
        slot->game->RenderExtract(services, alpha);
    }
}

bool ModuleSerialize(const EngineServices* services, const EngineStateWriter* writer) {
    InstanceSlot* slot = Slot(services);
    if (slot == nullptr || slot->game == nullptr || writer == nullptr || writer->write == nullptr) return false;
    std::vector<core::byte> bytes;
    const usize size = slot->game->Serialize(bytes);
    return writer->write(writer->ctx, kStateSchemaVersion, bytes.data(), size);
}

bool ModuleDeserialize(const EngineServices* services, const EngineStateView* state) {
    InstanceSlot* slot = Slot(services);
    if (slot == nullptr || slot->game == nullptr || state == nullptr || state->schema_version != kStateSchemaVersion) {
        return false;
    }
    return slot->game->Deserialize(
        core::ByteSpan{reinterpret_cast<const core::byte*>(state->data), state->size});
}

const GameModuleApi kGameModuleApi{
    ENGINE_CONTRACT_ABI_VERSION,
    static_cast<u32>(sizeof(GameModuleApi)),
    kStateSchemaVersion,
    ENGINE_GAME_MODULE_FLAG_HOT_RELOADABLE | ENGINE_GAME_MODULE_FLAG_STATE_HANDOVER |
        ENGINE_GAME_MODULE_FLAG_RENDER_EXTRACT,
    "bof3",
    "0.3.0",
    &ModuleLoad,
    &ModuleQuiesce,
    &ModuleUnload,
    &ModuleTick,
    &ModuleRenderExtract,
    &ModuleSerialize,
    &ModuleDeserialize,
};

} // namespace

extern "C" OPENBOF3_GAME_MODULE_VISIBLE const GameModuleApi* engine_game_module_get_api(void) {
    return &kGameModuleApi;
}
