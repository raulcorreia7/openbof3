#pragma once

// Internal Luau 0.750 O2 sandbox helpers shared by SettingsStage, DataStage, and ControlStage.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/types.hpp>
#include <engine/core/vfs/vfs.hpp>
#include <engine/sim/luau_host.hpp>
#include <engine/sim/luau_sandbox.hpp>

#include <ankerl/unordered_dense.h>
#include <lua.h>
#include <luacode.h>
#include <lualib.h>
#include <memory>
#include <modding/settings_stage.hpp>
#include <vector>

namespace modding::detail {

using core::Expected;
using core::Opt;
using core::Str;
using core::StrView;
using core::usize;

struct SandboxVm : sim::luau_sandbox::QuotaState {
    lua_State* l = nullptr;

    StrView current_mod_id;
    ankerl::unordered_dense::map<Str, std::shared_ptr<const io::Mount>> mod_mounts;
    ankerl::unordered_dense::map<Str, ankerl::unordered_dense::map<Str, int>> require_caches;
    ankerl::unordered_dense::map<Str, std::vector<Str>> require_stacks;
    ankerl::unordered_dense::map<Str, int> mod_envs;

    explicit SandboxVm(sim::LuauQuotas q);
    ~SandboxVm();

    SandboxVm(const SandboxVm&) = delete;
    SandboxVm& operator=(const SandboxVm&) = delete;

    [[nodiscard]] int GetOrCreateEnv(StrView mod_id);
    void ResetModRequireCache(StrView mod_id);
    [[nodiscard]] Expected<void, Str> CompileAndLoad(StrView chunk_name, StrView source) const;
    [[nodiscard]] int PcallWithQuota(StrView mod_id, int nargs, int nresults);
    [[nodiscard]] Expected<void, Str> RunChunk(StrView mod_id, StrView chunk_name, StrView source);
};

[[nodiscard]] bool IsUnsafeRequirePath(StrView path) noexcept;
[[nodiscard]] Str NormalizeRequirePath(StrView raw);
[[nodiscard]] Opt<Str> LoadRequireSource(const io::Mount& mount, StrView normalized, usize max_bytes);

void PushSettingValue(lua_State* l, const SettingValue& val);
void PushFrozenSettingsTable(lua_State* l, const FrozenSettings& settings, bool startup_only);

} // namespace modding::detail
