#include "luau_vm_util.hpp"

namespace modding::detail {

namespace {

bool SafeRequireImpl(lua_State* l, SandboxVm* vm, StrView path) {
    if (vm == nullptr || vm->current_mod_id.empty()) {
        return sim::luau_sandbox::PushLuaErrorMessage(l, "sandbox: module not found");
    }
    const Str mod_key(vm->current_mod_id);
    const auto mit = vm->mod_mounts.find(mod_key);
    if (mit == vm->mod_mounts.end() || !mit->second) {
        return sim::luau_sandbox::PushLuaErrorMessage(l, "sandbox: module not found");
    }
    const sim::luau_sandbox::SafeRequireContext ctx{
        .mod_id = vm->current_mod_id,
        .mount = mit->second.get(),
        .max_script_bytes = vm->quotas.max_script_bytes,
        .require_cache = &vm->require_caches[mod_key],
        .require_stack = &vm->require_stacks[mod_key],
        .get_or_create_env = [](void* u, StrView mod_id) { return static_cast<SandboxVm*>(u)->GetOrCreateEnv(mod_id); },
        .invoke = [](void* u, StrView mod_id, int nargs,
                     int nresults) { return static_cast<SandboxVm*>(u)->PcallWithQuota(mod_id, nargs, nresults); },
        .user = vm,
    };
    return sim::luau_sandbox::ExecuteSafeRequire(l, ctx, path);
}

int SafeRequire(lua_State* l) {
    auto* vm = static_cast<SandboxVm*>(lua_touserdata(l, lua_upvalueindex(1)));
    usize len = 0;
    const char* raw = luaL_checklstring(l, 1, &len);
    const StrView path{raw, len};
    if (!SafeRequireImpl(l, vm, path)) {
        lua_error(l);
    }
    return 1;
}

void PushScopeMap(lua_State* l, const ankerl::unordered_dense::map<Str, SettingValue>& values) {
    lua_createtable(l, 0, static_cast<int>(values.size()));
    for (const auto& [name, val] : values) {
        lua_createtable(l, 0, 1);
        PushSettingValue(l, val);
        lua_setfield(l, -2, "value");
        lua_setreadonly(l, -1, 1);
        lua_setfield(l, -2, name.c_str());
    }
    lua_setreadonly(l, -1, 1);
}

} // namespace

bool IsUnsafeRequirePath(StrView path) noexcept {
    return sim::luau_sandbox::IsUnsafeRequirePath(path);
}

Str NormalizeRequirePath(StrView raw) {
    return sim::luau_sandbox::NormalizeRequirePath(raw);
}

Opt<Str> LoadRequireSource(const io::Mount& mount, StrView normalized, usize max_bytes) {
    return sim::luau_sandbox::LoadRequireSource(mount, normalized, max_bytes);
}

SandboxVm::SandboxVm(sim::LuauQuotas q) : sim::luau_sandbox::QuotaState{q} {
    l = sim::luau_sandbox::CreateSandboxedState(*this, &SafeRequire, this);
}

SandboxVm::~SandboxVm() {
    if (l != nullptr) {
        lua_close(l);
        l = nullptr;
    }
}

int SandboxVm::GetOrCreateEnv(StrView mod_id) {
    const Str key(mod_id);
    if (const auto it = mod_envs.find(key); it != mod_envs.end() && it->second != LUA_NOREF) {
        return it->second;
    }
    lua_newtable(l);
    lua_newtable(l);
    lua_pushvalue(l, LUA_GLOBALSINDEX);
    lua_setfield(l, -2, "__index");
    lua_setmetatable(l, -2);
    const int ref = lua_ref(l, -1);
    lua_pop(l, 1);
    mod_envs.insert_or_assign(key, ref);
    return ref;
}

void SandboxVm::ResetModRequireCache(StrView mod_id) {
    const Str key(mod_id);
    if (const auto it = require_caches.find(key); it != require_caches.end()) {
        for (const auto& [_, ref] : it->second) {
            if (l != nullptr) lua_unref(l, ref);
        }
        it->second.clear();
    }
    if (const auto sit = require_stacks.find(key); sit != require_stacks.end()) {
        sit->second.clear();
    }
}

Expected<void, Str> SandboxVm::CompileAndLoad(StrView chunk_name, StrView source) const {
    return sim::luau_sandbox::CompileAndLoadChunk(l, chunk_name, source, quotas.max_script_bytes);
}

int SandboxVm::PcallWithQuota(StrView mod_id, int nargs, int nresults) {
    const StrView prev_mod = current_mod_id;
    const bool prev_armed = interrupt_armed;
    const u64 prev_ticks = interrupt_ticks;
    current_mod_id = mod_id;
    if (!prev_armed) {
        interrupt_ticks = 0;
        interrupt_armed = true;
    }
    const int rc = lua_pcall(l, nargs, nresults, 0);
    current_mod_id = prev_mod;
    interrupt_armed = prev_armed;
    if (!prev_armed) interrupt_ticks = prev_ticks;
    return rc;
}

Expected<void, Str> SandboxVm::RunChunk(StrView mod_id, StrView chunk_name, StrView source) {
    if (auto loaded = CompileAndLoad(chunk_name, source); !loaded) return loaded;
    const int env_ref = GetOrCreateEnv(mod_id);
    lua_getref(l, env_ref);
    lua_setfenv(l, -2);
    if (PcallWithQuota(mod_id, 0, 0) != 0) {
        const char* err = lua_tostring(l, -1);
        Str msg = err != nullptr ? Str(err) : Str("luau runtime error");
        lua_pop(l, 1);
        return std::unexpected(std::move(msg));
    }
    return {};
}

void PushSettingValue(lua_State* l, const SettingValue& val) {
    if (const auto* b = std::get_if<bool>(&val)) {
        lua_pushboolean(l, *b ? 1 : 0);
    } else if (const auto* i = std::get_if<i64>(&val)) {
        lua_pushnumber(l, static_cast<double>(*i));
    } else if (const auto* f = std::get_if<f64>(&val)) {
        lua_pushnumber(l, *f);
    } else if (const auto* s = std::get_if<Str>(&val)) {
        lua_pushlstring(l, s->data(), s->size());
    } else {
        lua_pushnil(l);
    }
}

void PushFrozenSettingsTable(lua_State* l, const FrozenSettings& settings, bool startup_only) {
    constexpr int kAllScopesCount = 3;
    lua_createtable(l, 0, startup_only ? 1 : kAllScopesCount);
    PushScopeMap(l, settings.Values(SettingScope::Startup));
    lua_setfield(l, -2, "startup");
    if (!startup_only) {
        PushScopeMap(l, settings.Values(SettingScope::RuntimeGlobal));
        lua_setfield(l, -2, "global");
        PushScopeMap(l, settings.Values(SettingScope::RuntimePerUser));
        lua_setfield(l, -2, "player");
    }
    lua_setreadonly(l, -1, 1);
}

} // namespace modding::detail
