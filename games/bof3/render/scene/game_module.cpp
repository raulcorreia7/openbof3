#include <bof3/render/scene/session.hpp>
#include <openbof/contract.hpp>
#include <openbof/sdk/game_api.h>

#include <optional>
#include <vector>

namespace {

using namespace ::core;

inline constexpr u32 kSessionStateSchemaVersion = 2u;

struct ShellInstanceSlot {
    std::optional<bof3::Session> session{};
};

ShellInstanceSlot* Slot(const openbof::HostServiceTable* services) noexcept {
    if (!openbof::SupportsPlay(services)) return nullptr;
    return static_cast<ShellInstanceSlot*>(
        services->instance_storage(services->host, sizeof(ShellInstanceSlot), alignof(ShellInstanceSlot)));
}

bool ModuleLoad(const openbof::HostServiceTable* services, bool is_reload) {
    ShellInstanceSlot* slot = Slot(services);
    if (slot == nullptr) return false;
    if (!slot->session.has_value()) slot->session.emplace();
    return slot->session->Load(services, is_reload);
}

void ModuleQuiesce(const openbof::HostServiceTable* services, bool is_reload) {
    if (ShellInstanceSlot* slot = Slot(services); slot != nullptr && slot->session.has_value()) {
        slot->session->Quiesce(services, is_reload);
    }
}

void ModuleUnload(const openbof::HostServiceTable* services, bool is_reload) {
    ShellInstanceSlot* slot = Slot(services);
    if (slot == nullptr || !slot->session.has_value()) return;
    slot->session->Unload(services, is_reload);
    slot->session.reset();
}

void ModuleTick(const openbof::HostServiceTable* services, f64 dt) {
    if (ShellInstanceSlot* slot = Slot(services); slot != nullptr && slot->session.has_value()) {
        slot->session->Tick(services, dt);
    }
}

void ModuleRenderExtract(const openbof::HostServiceTable* services, f64 alpha) {
    if (ShellInstanceSlot* slot = Slot(services); slot != nullptr && slot->session.has_value()) {
        slot->session->RenderExtract(services, alpha);
    }
}

bool ModuleSerialize(const openbof::HostServiceTable* services, const openbof::StateWriter* writer) {
    ShellInstanceSlot* slot = Slot(services);
    if (slot == nullptr || !slot->session.has_value() || writer == nullptr || writer->write == nullptr) return false;
    std::vector<byte> bytes{};
    const usize size = slot->session->Serialize(bytes);
    return writer->write(writer->ctx, kSessionStateSchemaVersion, bytes.data(), size);
}

bool ModuleDeserialize(const openbof::HostServiceTable* services, const openbof::StateView* state) {
    ShellInstanceSlot* slot = Slot(services);
    if (slot == nullptr || !slot->session.has_value() || state == nullptr ||
        state->schema_version != kSessionStateSchemaVersion) {
        return false;
    }
    return slot->session->Deserialize(ByteSpan{reinterpret_cast<const byte*>(state->data), state->size});
}

bool ModuleReloadMods(const openbof::HostServiceTable* services, const openbof::StrView* mod_paths, usize mod_count) {
    ShellInstanceSlot* slot = Slot(services);
    if (slot == nullptr || !slot->session.has_value()) return false;
    return slot->session->ReloadMods(services, mod_paths, mod_count);
}

bool ModuleQueryDomainJson(const openbof::HostServiceTable* services, openbof::StrView domain_name, char* out_json,
                           usize capacity, usize* out_size) {
    ShellInstanceSlot* slot = Slot(services);
    if (slot == nullptr || !slot->session.has_value()) return false;
    const StrView domain = domain_name.utf8 != nullptr ? StrView{domain_name.utf8, domain_name.size} : StrView{};
    return slot->session->QueryDomainJSON(domain, out_json, capacity, out_size);
}

bool ModuleExecDevCommand(const openbof::HostServiceTable* services, openbof::StrView command_line, char* out_reply,
                          usize capacity, usize* out_size) {
    ShellInstanceSlot* slot = Slot(services);
    if (slot == nullptr || !slot->session.has_value()) return false;
    const StrView cmd = command_line.utf8 != nullptr ? StrView{command_line.utf8, command_line.size} : StrView{};
    return slot->session->ExecDevCommand(cmd, out_reply, capacity, out_size);
}

const openbof::GameModuleContract kShellModuleApi{
    openbof::kContractABIVersion,
    static_cast<u32>(sizeof(openbof::GameModuleContract)),
    kSessionStateSchemaVersion,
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
