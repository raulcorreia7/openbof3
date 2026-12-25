#include <bof3/render/scene/scene_host.hpp>
#include <openbof/contract.hpp>
#include <openbof/sdk/game_api.h>

#include <new>
#include <vector>

namespace {

using namespace core;

struct ShellInstanceSlot {
    bof3::shell::ShellHost* host = nullptr;
};

ShellInstanceSlot* Slot(const openbof::HostServiceTable* services) noexcept {
    if (!openbof::SupportsPlay(services)) return nullptr;
    return static_cast<ShellInstanceSlot*>(
        services->instance_storage(services->host, sizeof(ShellInstanceSlot), alignof(ShellInstanceSlot)));
}

bool ModuleLoad(const openbof::HostServiceTable* services, bool is_reload) {
    ShellInstanceSlot* slot = Slot(services);
    if (slot == nullptr) return false;
    if (slot->host == nullptr) {
        slot->host = new (std::nothrow) bof3::shell::ShellHost();
        if (slot->host == nullptr) return false;
    }
    return slot->host->Load(services, is_reload);
}

void ModuleQuiesce(const openbof::HostServiceTable* services, bool is_reload) {
    if (ShellInstanceSlot* slot = Slot(services); slot != nullptr && slot->host != nullptr) {
        slot->host->Quiesce(services, is_reload);
    }
}

void ModuleUnload(const openbof::HostServiceTable* services, bool is_reload) {
    ShellInstanceSlot* slot = Slot(services);
    if (slot == nullptr || slot->host == nullptr) return;
    slot->host->Unload(services, is_reload);
    delete slot->host;
    slot->host = nullptr;
}

void ModuleTick(const openbof::HostServiceTable* services, f64 dt) {
    if (ShellInstanceSlot* slot = Slot(services); slot != nullptr && slot->host != nullptr) {
        slot->host->Tick(services, dt);
    }
}

void ModuleRenderExtract(const openbof::HostServiceTable* services, f64 alpha) {
    if (ShellInstanceSlot* slot = Slot(services); slot != nullptr && slot->host != nullptr) {
        slot->host->RenderExtract(services, alpha);
    }
}

bool ModuleSerialize(const openbof::HostServiceTable* services, const openbof::StateWriter* writer) {
    ShellInstanceSlot* slot = Slot(services);
    if (slot == nullptr || slot->host == nullptr || writer == nullptr || writer->write == nullptr) return false;
    std::vector<byte> bytes{};
    const usize size = slot->host->Serialize(bytes);
    return writer->write(writer->ctx, bof3::shell::kShellStateSchemaVersion, bytes.data(), size);
}

bool ModuleDeserialize(const openbof::HostServiceTable* services, const openbof::StateView* state) {
    ShellInstanceSlot* slot = Slot(services);
    if (slot == nullptr || slot->host == nullptr || state == nullptr ||
        state->schema_version != bof3::shell::kShellStateSchemaVersion) {
        return false;
    }
    return slot->host->Deserialize(ByteSpan{reinterpret_cast<const byte*>(state->data), state->size});
}

bool ModuleReloadMods(const openbof::HostServiceTable* services, const openbof::StrView* mod_paths, usize mod_count) {
    ShellInstanceSlot* slot = Slot(services);
    if (slot == nullptr || slot->host == nullptr) return false;
    return slot->host->ReloadMods(services, mod_paths, mod_count);
}

bool ModuleQueryDomainJson(const openbof::HostServiceTable* services, openbof::StrView domain_name, char* out_json,
                           usize capacity, usize* out_size) {
    ShellInstanceSlot* slot = Slot(services);
    if (slot == nullptr || slot->host == nullptr) return false;
    const StrView domain = domain_name.utf8 != nullptr ? StrView{domain_name.utf8, domain_name.size} : StrView{};
    return slot->host->QueryDomainJson(domain, out_json, capacity, out_size);
}

bool ModuleExecDevCommand(const openbof::HostServiceTable* services, openbof::StrView command_line, char* out_reply,
                          usize capacity, usize* out_size) {
    ShellInstanceSlot* slot = Slot(services);
    if (slot == nullptr || slot->host == nullptr) return false;
    const StrView cmd = command_line.utf8 != nullptr ? StrView{command_line.utf8, command_line.size} : StrView{};
    return slot->host->ExecDevCommand(cmd, out_reply, capacity, out_size);
}

const openbof::GameModuleContract kShellModuleApi{
    openbof::kContractABIVersion,
    static_cast<u32>(sizeof(openbof::GameModuleContract)),
    bof3::shell::kShellStateSchemaVersion,
    openbof::kModuleFlagHotReloadable | openbof::kModuleFlagStateHandover | openbof::kModuleFlagRenderExtract,
    "bof3",
    "0.5.0",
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

extern "C" OPENBOF3_GAME_MODULE_VISIBLE const openbof::GameModuleContract* engine_game_module_get_api(void) {
    return &kShellModuleApi;
}
