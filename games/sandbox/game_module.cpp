#define OPENBOF3_IMPLEMENT_GAME_MODULE
#include <openbof/contract.hpp>
#include <openbof/sdk/game_api.h>

#include "world.hpp"

#include <optional>
#include <string_view>

namespace {

struct InstanceSlot {
    std::optional<sandbox::SandboxWorld> world{};
};

InstanceSlot* ResolveSlot(const openbof::HostServiceTable* services) noexcept {
    if (!openbof::SupportsPlay(services)) return nullptr;
    return static_cast<InstanceSlot*>(
        services->instance_storage(services->host, sizeof(InstanceSlot), alignof(InstanceSlot)));
}

bool ModuleLoad(const openbof::HostServiceTable* services, bool is_reload) {
    InstanceSlot* slot = ResolveSlot(services);
    if (slot == nullptr) return false;
    if (!slot->world.has_value()) slot->world.emplace();
    return slot->world->Load(services, is_reload);
}

void ModuleQuiesce(const openbof::HostServiceTable* services, bool is_reload) {
    if (InstanceSlot* slot = ResolveSlot(services); slot != nullptr && slot->world.has_value()) {
        slot->world->Quiesce(services, is_reload);
    }
}

void ModuleUnload(const openbof::HostServiceTable* services, bool is_reload) {
    InstanceSlot* slot = ResolveSlot(services);
    if (slot == nullptr || !slot->world.has_value()) return;
    slot->world->Unload(services, is_reload);
    slot->world.reset();
}

void ModuleTick(const openbof::HostServiceTable* services, core::f64 dt) {
    if (InstanceSlot* slot = ResolveSlot(services); slot != nullptr && slot->world.has_value()) {
        slot->world->Tick(services, dt);
    }
}

void ModuleRenderExtract(const openbof::HostServiceTable* services, core::f64 alpha) {
    if (InstanceSlot* slot = ResolveSlot(services); slot != nullptr && slot->world.has_value()) {
        slot->world->RenderExtract(services, alpha);
    }
}

bool ModuleSerialize(const openbof::HostServiceTable* services, const openbof::StateWriter* writer) {
    InstanceSlot* slot = ResolveSlot(services);
    if (slot == nullptr || !slot->world.has_value()) return false;
    return slot->world->Serialize(writer);
}

bool ModuleDeserialize(const openbof::HostServiceTable* services, const openbof::StateView* state) {
    InstanceSlot* slot = ResolveSlot(services);
    if (slot == nullptr || !slot->world.has_value()) return false;
    return slot->world->Deserialize(state);
}

bool ModuleReloadMods(const openbof::HostServiceTable* services, const openbof::StrView* mod_paths,
                      core::usize mod_count) {
    InstanceSlot* slot = ResolveSlot(services);
    if (slot == nullptr || !slot->world.has_value()) return false;
    return slot->world->ReloadMods(services, mod_paths, mod_count);
}

bool ModuleQueryDomainJson(const openbof::HostServiceTable* services, openbof::StrView domain_name, char* out_json,
                           core::usize capacity, core::usize* out_size) {
    InstanceSlot* slot = ResolveSlot(services);
    if (slot == nullptr || !slot->world.has_value()) return false;
    const std::string_view domain{domain_name.utf8 != nullptr ? domain_name.utf8 : "", domain_name.size};
    return slot->world->QueryDomainJson(domain, out_json, capacity, out_size);
}

bool ModuleExecDevCommand(const openbof::HostServiceTable* services, openbof::StrView command_line, char* out_reply,
                          core::usize capacity, core::usize* out_size) {
    InstanceSlot* slot = ResolveSlot(services);
    if (slot == nullptr || !slot->world.has_value()) return false;
    const std::string_view cmd{command_line.utf8 != nullptr ? command_line.utf8 : "", command_line.size};
    return slot->world->ExecDevCommand(cmd, out_reply, capacity, out_size);
}

constexpr openbof::GameModuleContract kSandboxModuleApi{
    openbof::kContractABIVersion,
    static_cast<core::u32>(sizeof(openbof::GameModuleContract)),
    sandbox::kStateSchemaVersion,
    openbof::kModuleFlagHotReloadable | openbof::kModuleFlagStateHandover | openbof::kModuleFlagRenderExtract,
    "sandbox",
    "0.1.0",
    &ModuleLoad,
    &ModuleQuiesce,
    &ModuleUnload,
    &ModuleTick,
    &ModuleRenderExtract,
    &ModuleSerialize,
    &ModuleDeserialize,
    &ModuleReloadMods,
    &ModuleQueryDomainJson,
    &ModuleExecDevCommand,
};

} // namespace

extern "C" OPENBOF3_GAME_MODULE_EXPORT const openbof::GameModuleContract* engine_game_module_get_api(void) {
    return &kSandboxModuleApi;
}
