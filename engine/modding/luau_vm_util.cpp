#include "luau_vm_util.hpp"

#include <algorithm>
#include <cstdlib>

namespace modding::detail {

namespace {

void* QuotaAlloc(void* ud, void* ptr, usize osize, usize nsize) {
    auto* vm = static_cast<SandboxVm*>(ud);
    if (nsize == 0) {
        if (ptr != nullptr) {
            vm->bytes_allocated = vm->bytes_allocated >= osize ? (vm->bytes_allocated - osize) : 0u;
            std::free(ptr);
        }
        return nullptr;
    }
    const usize old_bytes = ptr != nullptr ? osize : 0u;
    if (nsize > old_bytes) {
        const usize delta = nsize - old_bytes;
        if (delta > vm->quotas.max_memory_bytes || vm->bytes_allocated > vm->quotas.max_memory_bytes - delta) {
            return nullptr;
        }
    }
    void* mem = std::realloc(ptr, nsize);
    if (mem == nullptr) return nullptr;
    if (nsize >= old_bytes) {
        vm->bytes_allocated += (nsize - old_bytes);
    } else {
        const usize shrink = old_bytes - nsize;
        vm->bytes_allocated = vm->bytes_allocated >= shrink ? (vm->bytes_allocated - shrink) : 0u;
    }
    return mem;
}

void InterruptCb(lua_State* l, int gc) {
    if (gc >= 0) return;
    auto* vm = static_cast<SandboxVm*>(lua_getthreaddata(l));
    if (vm == nullptr || !vm->interrupt_armed) return;
    if (++vm->interrupt_ticks > vm->quotas.max_interrupt_ticks) {
        luaL_error(l, "luau instruction quota exceeded");
    }
}

bool PushRequireError(lua_State* l, StrView message) {
    luaL_where(l, 1);
    lua_pushlstring(l, message.data(), message.size());
    lua_concat(l, 2);
    return false;
}

bool SafeRequireImpl(lua_State* l, SandboxVm* vm, StrView path) {
    if (IsUnsafeRequirePath(path)) {
        return PushRequireError(l, "sandbox: blocked unsafe require path");
    }
    if (vm == nullptr || vm->current_mod_id.empty()) {
        return PushRequireError(l, "sandbox: module not found");
    }
    const Str mod_key(vm->current_mod_id);
    const auto mit = vm->mod_mounts.find(mod_key);
    if (mit == vm->mod_mounts.end() || !mit->second) {
        return PushRequireError(l, "sandbox: module not found");
    }
    const Str norm = NormalizeRequirePath(path);
    auto& cache = vm->require_caches[mod_key];
    if (const auto cit = cache.find(norm); cit != cache.end()) {
        lua_getref(l, cit->second);
        return true;
    }
    auto& stack = vm->require_stacks[mod_key];
    if (std::ranges::find(stack, norm) != stack.end()) {
        return PushRequireError(l, "sandbox: require cycle detected");
    }
    auto src = LoadRequireSource(*mit->second, norm, vm->quotas.max_script_bytes);
    if (!src) {
        return PushRequireError(l, "sandbox: module not found");
    }
    const Str chunk = mod_key + "/" + norm + ".luau";
    auto loaded = vm->CompileAndLoad(chunk, *src);
    if (!loaded) {
        return PushRequireError(l, loaded.error());
    }
    const int env_ref = vm->GetOrCreateEnv(mod_key);
    lua_getref(l, env_ref);
    lua_setfenv(l, -2);
    stack.push_back(norm);
    const int rc = vm->PcallWithQuota(mod_key, 0, 1);
    stack.pop_back();
    if (rc != 0) {
        return false;
    }
    if (lua_isnil(l, -1)) {
        lua_pop(l, 1);
        lua_pushboolean(l, 1);
    }
    const int ref = lua_ref(l, -1);
    cache.insert_or_assign(norm, ref);
    return true;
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
    return path.empty() || path.front() == '/' || path.front() == '\\' || path.contains("..") || path.contains(':') ||
           path.contains('\0');
}

Str NormalizeRequirePath(StrView raw) {
    Str out;
    out.reserve(raw.size());
    for (char ch : raw) {
        out.push_back((ch == '.' || ch == '\\') ? '/' : ch);
    }
    constexpr StrView kLuauSuffix = "/luau";
    if (out.ends_with(kLuauSuffix)) {
        out.resize(out.size() - kLuauSuffix.size());
    }
    return out;
}

Opt<Str> LoadRequireSource(const io::Mount& mount, StrView normalized, usize max_bytes) {
    const Str direct = Str(normalized) + ".luau";
    if (auto src = io::ReadText(mount, direct, max_bytes)) return std::move(*src);
    const Str scripts_path = "scripts/" + direct;
    if (auto src = io::ReadText(mount, scripts_path, max_bytes)) return std::move(*src);
    return std::nullopt;
}

SandboxVm::SandboxVm(sim::LuauQuotas q) : quotas(q) {
    l = lua_newstate(&QuotaAlloc, this);
    if (l == nullptr) return;
    lua_setthreaddata(l, this);
    lua_callbacks(l)->interrupt = &InterruptCb;
    luaL_openlibs(l);

    for (const char* blocked : {"os", "io", "dofile", "loadfile", "load", "loadstring", "collectgarbage", "debug"}) {
        lua_pushnil(l);
        lua_setglobal(l, blocked);
    }

    lua_pushlightuserdata(l, this);
    lua_pushcclosure(l, &SafeRequire, "require", 1);
    lua_setglobal(l, "require");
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
    if (l == nullptr) return std::unexpected(Str{"Luau VM not initialized"});
    if (source.size() > quotas.max_script_bytes) {
        return std::unexpected(Str(chunk_name) + ": script exceeds size quota");
    }
    lua_CompileOptions opts{};
    opts.optimizationLevel = 2;
    opts.debugLevel = 1;
    usize bc_size = 0;
    char* bc = luau_compile(source.data(), source.size(), &opts, &bc_size);
    if (bc == nullptr) return std::unexpected(Str{"luau_compile returned null"});
    const Str cname = "@" + Str(chunk_name);
    const int rc = luau_load(l, cname.c_str(), bc, bc_size, 0);
    std::free(bc);
    if (rc != 0) {
        const char* err = lua_tostring(l, -1);
        Str msg = err != nullptr ? Str(err) : Str("luau load error");
        lua_pop(l, 1);
        return std::unexpected(std::move(msg));
    }
    return {};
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
