#include <engine/core/hash.hpp>
#include <engine/core/random/rng.hpp>
#include <engine/core/vfs/path.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/sim/luau_sandbox.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <list>
#include <lua.h>
#include <luacode.h>
#include <lualib.h>
#include <mutex>
#include <new>

namespace sim::luau_sandbox {

namespace {

constexpr u64 kDefaultDeterministicSeed = 0x5EED'1234'CAFE'BABEULL;
constexpr cstr kRngRegistryKey = "__luau_rng_state__";

int DeterministicMathRandom(lua_State* l) {
    auto* rng = static_cast<core::Xoshiro256PlusPlus*>(lua_touserdata(l, lua_upvalueindex(1)));
    const int argc = lua_gettop(l);
    if (argc == 0) {
        lua_pushnumber(l, rng->NextF64());
        return 1;
    }
    if (argc == 1) {
        const f64 u = luaL_checknumber(l, 1);
        if (!std::isfinite(u) || std::trunc(u) != u || u < 1.0) {
            luaL_error(l, "math.random interval is empty");
        }
        const auto upper = static_cast<u64>(u);
        const u64 picked = rng->Range(1u, upper);
        lua_pushnumber(l, static_cast<f64>(picked));
        return 1;
    }
    if (argc == 2) {
        const f64 lo = luaL_checknumber(l, 1);
        const f64 hi = luaL_checknumber(l, 2);
        if (!std::isfinite(lo) || !std::isfinite(hi) || std::trunc(lo) != lo || std::trunc(hi) != hi || hi < lo) {
            luaL_error(l, "math.random interval is empty");
        }
        const auto span = static_cast<u64>(hi - lo);
        const f64 picked = lo + static_cast<f64>(rng->Range(0u, span));
        lua_pushnumber(l, picked);
        return 1;
    }
    luaL_error(l, "wrong number of arguments to 'math.random'");
}

void InstallDeterministicMathRandom(lua_State* l) {
    lua_getglobal(l, "math");
    if (!lua_istable(l, -1)) {
        lua_pop(l, 1);
        return;
    }
    void* mem = lua_newuserdata(l, sizeof(core::Xoshiro256PlusPlus));
    new (mem) core::Xoshiro256PlusPlus(kDefaultDeterministicSeed);
    lua_pushvalue(l, -1);
    lua_setfield(l, LUA_REGISTRYINDEX, kRngRegistryKey);
    lua_pushcclosure(l, &DeterministicMathRandom, "random", 1);
    lua_setfield(l, -2, "random");

    lua_pushnil(l);
    lua_setfield(l, -2, "randomseed");
    lua_pop(l, 1);
}

struct BytecodeCacheKey {
    u64 content_hash = 0u;
    usize source_len = 0u;
    i32 opt_level = 0;
    i32 debug_level = 0;

    bool operator==(const BytecodeCacheKey&) const = default;
};

struct BytecodeCacheKeyHash {
    using is_avalanching = void;

    [[nodiscard]] usize operator()(const BytecodeCacheKey& k) const noexcept {
        u64 h = core::Fnv1a64MixU64(k.content_hash, static_cast<u64>(k.source_len));
        const u64 levels = (static_cast<u64>(static_cast<u32>(k.opt_level)) << 32u) |
                           static_cast<u64>(static_cast<u32>(k.debug_level));
        return static_cast<usize>(core::Fnv1a64MixU64(h, levels));
    }
};

struct BytecodeCacheEntry {
    Str source;
    Str bytecode;
    usize entry_bytes = 0u;
};

struct BytecodeCache {
    // Generous LRU byte budget (no entry-count cap; old 512 / 8 MiB cliff removed).
    static constexpr usize kDefaultMaxBytes = usize{256u} * 1024u * 1024u;

    struct Node {
        BytecodeCacheEntry entry;
        std::list<BytecodeCacheKey>::iterator lru_it;
    };

    std::mutex mutex;
    std::list<BytecodeCacheKey> lru_order;
    ankerl::unordered_dense::map<BytecodeCacheKey, Node, BytecodeCacheKeyHash> entries;
    usize max_bytes = kDefaultMaxBytes;
    usize total_bytes = 0u;

    [[nodiscard]] bool Lookup(const BytecodeCacheKey& key, StrView source, Str& out_bytecode) {
        std::scoped_lock lock{mutex};
        const auto it = entries.find(key);
        if (it == entries.end() || it->second.entry.source != source) return false;
        lru_order.splice(lru_order.begin(), lru_order, it->second.lru_it);
        out_bytecode = it->second.entry.bytecode;
        return true;
    }

    void Store(const BytecodeCacheKey& key, StrView source, const char* bytecode, usize bytecode_size) {
        const usize entry_bytes = source.size() + bytecode_size;
        std::scoped_lock lock{mutex};
        if (max_bytes > 0u && entry_bytes > max_bytes) return;
        if (const auto existing = entries.find(key); existing != entries.end()) {
            total_bytes = total_bytes >= existing->second.entry.entry_bytes
                              ? (total_bytes - existing->second.entry.entry_bytes)
                              : 0u;
            existing->second.entry = BytecodeCacheEntry{Str(source), Str(bytecode, bytecode_size), entry_bytes};
            total_bytes += entry_bytes;
            lru_order.splice(lru_order.begin(), lru_order, existing->second.lru_it);
        } else {
            lru_order.push_front(key);
            entries.emplace(key, Node{BytecodeCacheEntry{Str(source), Str(bytecode, bytecode_size), entry_bytes},
                                      lru_order.begin()});
            total_bytes += entry_bytes;
        }
        while (max_bytes > 0u && total_bytes > max_bytes && !lru_order.empty()) {
            const BytecodeCacheKey oldest_key = lru_order.back();
            lru_order.pop_back();
            if (const auto old_it = entries.find(oldest_key); old_it != entries.end()) {
                total_bytes = total_bytes >= old_it->second.entry.entry_bytes
                                  ? (total_bytes - old_it->second.entry.entry_bytes)
                                  : 0u;
                entries.erase(old_it);
            }
        }
    }
};

BytecodeCache& GlobalBytecodeCache() {
    static BytecodeCache cache{};
    return cache;
}

} // namespace

void* QuotaAlloc(void* ud, void* ptr, usize osize, usize nsize) noexcept {
    auto* quota = static_cast<QuotaState*>(ud);
    if (nsize == 0) {
        if (ptr != nullptr) {
            quota->bytes_allocated = quota->bytes_allocated >= osize ? (quota->bytes_allocated - osize) : 0u;
            std::free(ptr);
        }
        return nullptr;
    }

    const usize old_bytes = ptr != nullptr ? osize : 0u;
    const usize max_mem = quota->quotas.max_memory_bytes;
    if (max_mem > 0u && nsize > old_bytes) {
        const usize delta = nsize - old_bytes;
        if (delta > max_mem || quota->bytes_allocated > max_mem - delta) {
            return nullptr;
        }
    }

    void* mem = std::realloc(ptr, nsize);
    if (mem == nullptr) return nullptr;

    if (nsize >= old_bytes) {
        quota->bytes_allocated += (nsize - old_bytes);
    } else {
        const usize shrink = old_bytes - nsize;
        quota->bytes_allocated = quota->bytes_allocated >= shrink ? (quota->bytes_allocated - shrink) : 0u;
    }
    return mem;
}

void InterruptCallback(lua_State* l, int gc) {
    if (gc >= 0) return;
    auto* quota = static_cast<QuotaState*>(lua_getthreaddata(l));
    if (quota == nullptr || !quota->interrupt_armed || quota->quotas.max_interrupt_ticks == 0u) return;
    if (++quota->interrupt_ticks > quota->quotas.max_interrupt_ticks) {
        luaL_error(l, "luau instruction quota exceeded");
    }
}

lua_State* CreateSandboxedState(QuotaState& quota, int (*require_fn)(lua_State*), void* require_ud) {
    lua_State* l = lua_newstate(&QuotaAlloc, &quota);
    if (l == nullptr) return nullptr;
    lua_setthreaddata(l, &quota);
    lua_callbacks(l)->interrupt = &InterruptCallback;

    luaL_openlibs(l);
    for (const char* blocked :
         {"os", "io", "dofile", "loadfile", "load", "loadstring", "collectgarbage", "debug", "getfenv", "setfenv"}) {
        lua_pushnil(l);
        lua_setglobal(l, blocked);
    }
    InstallDeterministicMathRandom(l);

    if (require_fn != nullptr) {
        lua_pushlightuserdata(l, require_ud);
        lua_pushcclosure(l, require_fn, "require", 1);
        lua_setglobal(l, "require");
    }
    return l;
}

lua_State* CreateSandboxedThread(lua_State* root_l, QuotaState& quota, int& out_thread_ref) {
    out_thread_ref = LUA_NOREF;
    if (root_l == nullptr) return nullptr;
    luaL_sandbox(root_l);
    lua_State* thread_l = lua_newthread(root_l);
    if (thread_l == nullptr) return nullptr;
    out_thread_ref = lua_ref(root_l, -1);
    lua_pop(root_l, 1);
    lua_setthreaddata(thread_l, &quota);
    luaL_sandboxthread(thread_l);
    // Disable GETIMPORT global caching because multiple chunks and dynamic host/settings bindings run on this thread,
    // and bind _G to the thread's own isolated writable global table rather than the frozen root table.
    lua_setsafeenv(thread_l, LUA_GLOBALSINDEX, false);
    lua_pushvalue(thread_l, LUA_GLOBALSINDEX);
    lua_setglobal(thread_l, "_G");
    return thread_l;
}

void SeedStateRng(lua_State* l, core::u64 seed) noexcept {
    if (l == nullptr) return;
    lua_getfield(l, LUA_REGISTRYINDEX, kRngRegistryKey);
    if (auto* rng = static_cast<core::Xoshiro256PlusPlus*>(lua_touserdata(l, -1))) {
        *rng = core::Xoshiro256PlusPlus(seed);
    }
    lua_pop(l, 1);
}

bool IsUnsafeRequirePath(StrView path) noexcept {
    return path.empty() || path.front() == '/' || path.front() == '\\' || path.front() == '.' || path.back() == '/' ||
           path.back() == '\\' || path.contains("..") || path.contains("/.") || path.contains("\\.") ||
           path.contains("//") || path.contains("\\\\") || path.contains(':') || path.contains('\0');
}

Str NormalizeRequirePath(StrView raw) {
    auto out = io::NormalizePath(raw);
    if (!out) return {};
    std::ranges::replace(*out, '.', '/');
    constexpr StrView kLuauSuffix = "/luau";
    if (out->ends_with(kLuauSuffix)) out->resize(out->size() - kLuauSuffix.size());
    return std::move(*out);
}

Opt<Str> LoadRequireSource(const io::Mount& mount, StrView normalized, usize max_bytes) {
    const usize read_limit = max_bytes == 0u ? std::numeric_limits<usize>::max() : max_bytes;
    const Str direct = Str(normalized) + ".luau";
    if (auto src = io::ReadText(mount, direct, read_limit)) return std::move(*src);
    const Str scripts_path = "scripts/" + direct;
    if (auto src = io::ReadText(mount, scripts_path, read_limit)) return std::move(*src);
    return std::nullopt;
}

bool PushLuaErrorMessage(lua_State* l, StrView message) {
    luaL_where(l, 1);
    lua_pushlstring(l, message.data(), message.size());
    lua_concat(l, 2);
    return false;
}

Expected<void, Str> CompileAndLoadChunk(lua_State* l, StrView chunk_name, StrView source, usize max_script_bytes) {
    if (l == nullptr) return std::unexpected(Str{"Luau VM not initialized"});
    if (max_script_bytes > 0u && source.size() > max_script_bytes) {
        return std::unexpected(Str(chunk_name) + ": script too large");
    }
    lua_CompileOptions opts{};
    opts.optimizationLevel = 2;
    opts.debugLevel = 1;

    const BytecodeCacheKey key{
        .content_hash = core::Fnv1a64Str(source),
        .source_len = source.size(),
        .opt_level = opts.optimizationLevel,
        .debug_level = opts.debugLevel,
    };

    const Str cname = "@" + Str(chunk_name);
    Str cached_bytecode;
    int load_rc = 0;
    if (GlobalBytecodeCache().Lookup(key, source, cached_bytecode)) {
        load_rc = luau_load(l, cname.c_str(), cached_bytecode.data(), cached_bytecode.size(), 0);
    } else {
        usize bytecode_size = 0;
        char* bytecode = luau_compile(source.data(), source.size(), &opts, &bytecode_size);
        if (bytecode == nullptr) {
            return std::unexpected(Str{"luau_compile returned null"});
        }
        load_rc = luau_load(l, cname.c_str(), bytecode, bytecode_size, 0);
        if (load_rc == 0) {
            GlobalBytecodeCache().Store(key, source, bytecode, bytecode_size);
        }
        std::free(bytecode);
    }

    if (load_rc != 0) {
        const char* err = lua_tostring(l, -1);
        Str out{err != nullptr ? Str(err) : Str("luau load error")};
        lua_pop(l, 1);
        return std::unexpected(std::move(out));
    }
    return {};
}

bool ExecuteSafeRequire(lua_State* l, const SafeRequireContext& ctx, StrView path) {
    if (IsUnsafeRequirePath(path)) {
        return PushLuaErrorMessage(l, "sandbox: blocked unsafe require path");
    }
    if (ctx.mod_id.empty() || ctx.mount == nullptr || ctx.require_cache == nullptr || ctx.require_stack == nullptr ||
        ctx.invoke == nullptr) {
        return PushLuaErrorMessage(l, "sandbox: module not found");
    }

    const Str key = NormalizeRequirePath(path);
    if (key.empty()) return PushLuaErrorMessage(l, "sandbox: blocked unsafe require path");
    if (const auto cached = ctx.require_cache->find(key); cached != ctx.require_cache->end()) {
        lua_getref(l, cached->second);
        return true;
    }
    if (std::ranges::find(*ctx.require_stack, key) != ctx.require_stack->end()) {
        return PushLuaErrorMessage(l, "sandbox: require cycle detected");
    }
    auto source = LoadRequireSource(*ctx.mount, key, ctx.max_script_bytes);
    if (!source) {
        return PushLuaErrorMessage(l, "sandbox: module not found");
    }

    const Str chunk_name = Str(ctx.mod_id) + "/" + key + ".luau";
    auto loaded = CompileAndLoadChunk(l, chunk_name, *source, ctx.max_script_bytes);
    if (!loaded) {
        return PushLuaErrorMessage(l, loaded.error());
    }

    ctx.require_stack->push_back(key);
    const int rc = ctx.invoke(ctx.user, ctx.mod_id, 0, 1);
    ctx.require_stack->pop_back();
    if (rc != 0) {
        return false;
    }
    if (lua_isnil(l, -1)) {
        lua_pop(l, 1);
        lua_pushboolean(l, 1);
    }
    const int ref = lua_ref(l, -1);
    ctx.require_cache->insert_or_assign(key, ref);
    return true;
}

} // namespace sim::luau_sandbox
