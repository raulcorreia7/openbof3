#pragma once

#include "luau_vm_util.hpp"

#include <ankerl/unordered_dense.h>
#include <memory>
#include <modding/control_stage.hpp>
#include <vector>

namespace modding {

inline constexpr int kProtoHandleTag = 17;
inline constexpr u32 kSaveTagModStorage = 0x4D535432u;    // 'MST2'
inline constexpr u32 kSaveTagModMigrations = 0x4D4D4947u; // 'MMIG'
inline constexpr usize kMaxMigrationBytes = usize{4} << 20u;

struct NthTickHandler {
    Str mod_id;
    u64 interval = 1;
    int fn_ref = LUA_NOREF;
};

struct FilteredEventHandler {
    Str mod_id;
    Str event_name;
    int fn_ref = LUA_NOREF;
    std::vector<EventFilter> filters;
};

struct RemoteInterfaceEntry {
    Str owner_mod;
    ankerl::unordered_dense::map<Str, int> functions;
};

struct SavedControlRule {
    core::StrID owner{};
    core::StrID pipe_id{};
    core::StrID rule_id{};
    sim::RuleStage stage = sim::RuleStage::Resolve;
    i32 priority = 0;
    sim::RulePipeline<sim::LuauRuleContext>::RuleFn fn;
    int fn_ref = LUA_NOREF;
};

struct ControlModState {
    PackManifest manifest{};
    std::shared_ptr<const io::Mount> mount;
    int env_ref = LUA_NOREF;
    int storage_ref = LUA_NOREF;
    int on_init_ref = LUA_NOREF;
    int on_load_ref = LUA_NOREF;
    int on_config_changed_ref = LUA_NOREF;
    u64 reload_generation = 0;
    std::vector<SavedControlRule> rules;
    std::vector<Str> applied_migrations;
};

struct ControlStage::Impl {
    sim::SimWorld& world;
    detail::SandboxVm vm;
    core::RNGHub rng_hub;
    const PrototypeStore* store = nullptr;
    const sim::LuauRuleContext* active_rule = nullptr;

    std::vector<Str> mod_order;
    ankerl::unordered_dense::map<Str, ControlModState> mods;
    std::vector<NthTickHandler> nth_tick_handlers;
    std::vector<FilteredEventHandler> event_handlers;
    ankerl::unordered_dense::map<Str, RemoteInterfaceEntry> remote_interfaces;
    ankerl::unordered_dense::map<Str, ankerl::unordered_dense::map<Str, Str>> migration_renames;
    bool in_on_load = false;

    explicit Impl(sim::SimWorld& w, sim::LuauQuotas q, u64 seed) : world(w), vm(q), rng_hub(seed) {
        if (vm.l != nullptr) InstallControlGlobals();
    }

    ~Impl() { DetachAllRules(); }

    void DetachAllRules() {
        for (const auto& [_, st] : mods) {
            for (const auto& r : st.rules) {
                if (auto* pipe = world.Rules().find<sim::LuauRuleContext>(r.pipe_id)) {
                    (void)pipe->DetachRule(r.owner, r.rule_id);
                }
            }
        }
    }

    void InstallControlGlobals();
    void RegisterProtoHandleMetatable();
    void SetupModEnvironment(ControlModState& st, bool create_storage);
    void UnrefHandlersForMod(StrView mod_id, ControlModState& st);
    [[nodiscard]] Expected<void, Str> RunJsonMigration(StrView json_text);
    [[nodiscard]] Expected<void, Str> RunMigrationsForMod(ControlModState& st, MigrationReport& report);
    [[nodiscard]] Expected<void, Str> RunConfigurationChanged(const sim::SaveModDiffReport& diff);

    struct ReloadBackup {
        int env_ref = LUA_NOREF;
        int init_ref = LUA_NOREF;
        int load_ref = LUA_NOREF;
        int cfg_ref = LUA_NOREF;
        std::vector<SavedControlRule> rules;
        std::vector<NthTickHandler> ticks;
        std::vector<FilteredEventHandler> events;
        ankerl::unordered_dense::map<Str, RemoteInterfaceEntry> remotes;
    };

    ReloadBackup StashForReload(const Str& key, ControlModState& st);
    void RestoreReloadBackup(const Str& key, ControlModState& st, ReloadBackup& backup);
    void ReleaseReloadBackup(const ReloadBackup& backup) const;
};

} // namespace modding
