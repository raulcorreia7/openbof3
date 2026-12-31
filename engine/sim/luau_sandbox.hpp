#pragma once

// Shared sandboxed Luau VM primitives (quota allocator, interrupt guard, safe require, chunk compilation).

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/sim/luau_host.hpp>

#include <ankerl/unordered_dense.h>
#include <vector>

struct lua_State;

namespace sim::luau_sandbox {

struct QuotaState {
    LuauQuotas quotas{};
    core::usize bytes_allocated = 0;
    core::u64 interrupt_ticks = 0;
    bool interrupt_armed = false;
};

struct SafeRequireContext {
    core::StrView mod_id;
    const io::Mount* mount = nullptr;
    core::usize max_script_bytes = 0;
    ankerl::unordered_dense::map<core::Str, int>* require_cache = nullptr;
    std::vector<core::Str>* require_stack = nullptr;
    int (*invoke)(void* user, core::StrView mod_id, int nargs, int nresults) = nullptr;
    void* user = nullptr;
};

[[nodiscard]] void* QuotaAlloc(void* ud, void* ptr, core::usize osize, core::usize nsize) noexcept;
void InterruptCallback(lua_State* l, int gc);
[[nodiscard]] lua_State* CreateSandboxedState(QuotaState& quota, int (*require_fn)(lua_State*), void* require_ud);
[[nodiscard]] lua_State* CreateSandboxedThread(lua_State* root_l, QuotaState& quota, int& out_thread_ref);
void SeedStateRng(lua_State* l, core::u64 seed) noexcept;

[[nodiscard]] bool IsUnsafeRequirePath(core::StrView path) noexcept;
[[nodiscard]] core::Str NormalizeRequirePath(core::StrView raw);
[[nodiscard]] core::Opt<core::Str> LoadRequireSource(const io::Mount& mount, core::StrView normalized,
                                                     core::usize max_bytes);

bool PushLuaErrorMessage(lua_State* l, core::StrView message);
[[nodiscard]] core::Expected<void, core::Str> CompileAndLoadChunk(lua_State* l, core::StrView chunk_name,
                                                                  core::StrView source, core::usize max_script_bytes);
// Runs require() resolution without longjmping while C++ locals are alive; returns false after pushing an error
// onto the Lua stack so callers can invoke lua_error(l) safely from a clean C frame.
[[nodiscard]] bool ExecuteSafeRequire(lua_State* l, const SafeRequireContext& ctx, core::StrView path);

} // namespace sim::luau_sandbox
