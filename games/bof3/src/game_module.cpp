#include <bof3/world.hpp>
#include <openbof/contract.hpp>
#include <openbof/sdk/game_api.h>

#include <memory>
#include <new>
#include <vector>

namespace {

constexpr u32 kStateSchemaVersion = 1u;

struct InstanceSlot {
    bof3::Game* game = nullptr;
};

InstanceSlot* Slot(const openbof::HostServiceTable* services) noexcept {
    if (!openbof::SupportsPlay(services)) return nullptr;
    return static_cast<InstanceSlot*>(
        services->instance_storage(services->host, sizeof(InstanceSlot), alignof(InstanceSlot)));
}

bool ModuleLoad(const openbof::HostServiceTable* services, bool is_reload) {
    InstanceSlot* slot = Slot(services);
    if (slot == nullptr) return false;
    if (slot->game == nullptr) {
        slot->game = new (std::nothrow) bof3::Game();
        if (slot->game == nullptr) return false;
    }
    return slot->game->Load(services, is_reload);
}

void ModuleQuiesce(const openbof::HostServiceTable* services, bool is_reload) {
    if (InstanceSlot* slot = Slot(services); slot != nullptr && slot->game != nullptr) {
        slot->game->Quiesce(services, is_reload);
    }
}

void ModuleUnload(const openbof::HostServiceTable* services, bool is_reload) {
    InstanceSlot* slot = Slot(services);
    if (slot == nullptr || slot->game == nullptr) return;
    slot->game->Unload(services, is_reload);
    delete slot->game;
    slot->game = nullptr;
}

void ModuleTick(const openbof::HostServiceTable* services, f64 dt) {
    if (InstanceSlot* slot = Slot(services); slot != nullptr && slot->game != nullptr) {
        slot->game->Tick(services, dt);
    }
}

void ModuleRenderExtract(const openbof::HostServiceTable* services, f64 alpha) {
    if (InstanceSlot* slot = Slot(services); slot != nullptr && slot->game != nullptr) {
        slot->game->RenderExtract(services, alpha);
    }
}

bool ModuleSerialize(const openbof::HostServiceTable* services, const openbof::StateWriter* writer) {
    InstanceSlot* slot = Slot(services);
    if (slot == nullptr || slot->game == nullptr || writer == nullptr || writer->write == nullptr) return false;
    std::vector<core::byte> bytes;
    const usize size = slot->game->Serialize(bytes);
    return writer->write(writer->ctx, kStateSchemaVersion, bytes.data(), size);
}

bool ModuleDeserialize(const openbof::HostServiceTable* services, const openbof::StateView* state) {
    InstanceSlot* slot = Slot(services);
    if (slot == nullptr || slot->game == nullptr || state == nullptr || state->schema_version != kStateSchemaVersion) {
        return false;
    }
    return slot->game->Deserialize(core::ByteSpan{reinterpret_cast<const core::byte*>(state->data), state->size});
}

const openbof::GameModuleContract kGameModuleApi{
    openbof::kContractABIVersion,
    static_cast<u32>(sizeof(openbof::GameModuleContract)),
    kStateSchemaVersion,
    openbof::kModuleFlagHotReloadable | openbof::kModuleFlagStateHandover | openbof::kModuleFlagRenderExtract,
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

extern "C" OPENBOF3_GAME_MODULE_VISIBLE const openbof::GameModuleContract* engine_game_module_get_api(void) {
    return &kGameModuleApi;
}
