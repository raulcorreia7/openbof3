#include "campaign_mods.hpp"

#include <engine/core/log.hpp>
#include <engine/sim/mod_options.hpp>
#include <openbof3/modding/mod_runtime.hpp>

#include <utility>

namespace bof3 {
using engine::sim::ModOptions;
using engine::sim::ModStateSnapshot;

CampaignMods::~CampaignMods() {
    unpublish();
}

void CampaignMods::unpublish() noexcept {
    if (!runtime_) return;
    auto& ctx = runtime_->world().registry().ctx();
    if (ctx.find<ModOptions>() == options()) ctx.erase<ModOptions>();
}

engine::sim::ModOptions* CampaignMods::options() noexcept {
    return runtime_ ? runtime_->options() : nullptr;
}

ModStateSnapshot CampaignMods::candidate_state(const ModStateSnapshot* host) {
    if (runtime_) return runtime_->snapshot(host);
    return host ? *host : ModStateSnapshot{};
}

bool CampaignMods::preflight(openbof3::sdk::modding::ModRuntime* candidate) noexcept {
    if (!candidate) return true;
    const auto& rules = candidate->world().rules();
    using Context = engine::sim::LuauRuleContext;
    using engine::core::StrId;
    return rules.accepts<Context>(StrId{CampaignRulePipelines::damage}) &&
           rules.accepts<Context>(StrId{CampaignRulePipelines::encounter_distance});
}

std::expected<void, std::string> CampaignMods::commit(std::unique_ptr<openbof3::sdk::modding::ModRuntime> candidate,
                                                      CombatFormulas& combat, EncounterPacing& encounters,
                                                      entt::registry::context& ctx, const Validate& validate) {
    if (ctx.find<ModOptions>() != options() || (candidate && &candidate->world().registry().ctx() != &ctx))
        return std::unexpected("Campaign options belong to another session");
    if (!preflight(candidate.get())) return std::unexpected("Incompatible campaign rule pipeline");
    if (candidate) {
        if (auto result = candidate->start_control(runtime_.get(), validate); !result) return result;
    } else if (validate) {
        if (auto result = validate(); !result) return result;
    }

    control_.unbind();
    unpublish();
    runtime_ = std::move(candidate);
    if (runtime_) {
        control_.bind(*runtime_, combat, encounters);
        if (auto* active = options()) ctx.emplace<ModOptions&>(*active);
    }
    return {};
}

void CampaignMods::publish_snapshot(ModStateSnapshot& host) {
    if (runtime_) (void)runtime_->publish_snapshot(host);
}

void CampaignMods::release(entt::registry::context& ctx, ModStateSnapshot* host) noexcept {
    if (host && runtime_) {
        try {
            *host = runtime_->snapshot();
        } catch (...) {
            engine::core::log_emit(engine::core::LogChannel::Mods, engine::core::LogLevel::Error,
                                   "Failed to capture mod saves on unload");
        }
    }
    control_.unbind();
    if (ctx.find<ModOptions>() == options()) ctx.erase<ModOptions>();
    runtime_.reset();
}

} // namespace bof3
