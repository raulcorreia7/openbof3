#include "campaign_mods.hpp"

#include <engine/base/log.hpp>
#include <engine/sim/mod_options.hpp>
#include <openbof/modding/mod_runtime.hpp>

#include <utility>

namespace bof3 {
using sim::ModOptions;
using sim::ModStateSnapshot;

CampaignMods::~CampaignMods() {
    Unpublish();
}

void CampaignMods::Unpublish() noexcept {
    if (!m_runtime) return;
    auto& ctx = m_runtime->World().Registry().ctx();
    if (ctx.find<ModOptions>() == Options()) ctx.erase<ModOptions>();
}

sim::ModOptions* CampaignMods::Options() noexcept {
    return m_runtime ? m_runtime->Options() : nullptr;
}

ModStateSnapshot CampaignMods::CandidateState(const ModStateSnapshot* host) {
    if (m_runtime) return m_runtime->Snapshot(host);
    return host ? *host : ModStateSnapshot{};
}

bool CampaignMods::Preflight(openbof::modding::ModRuntime* candidate) noexcept {
    if (!candidate) return true;
    const auto& rules = candidate->World().Rules();
    using Context = sim::LuauRuleContext;
    using core::StrID;
    return rules.Accepts<Context>(StrID{CampaignRulePipelines::kDamage}) &&
           rules.Accepts<Context>(StrID{CampaignRulePipelines::kEncounterDistance});
}

std::expected<void, std::string> CampaignMods::Commit(std::unique_ptr<openbof::modding::ModRuntime> candidate,
                                                      CombatFormulas& combat, EncounterPacing& encounters,
                                                      entt::registry::context& ctx, const Validate& validate) {
    if (ctx.find<ModOptions>() != Options() || (candidate && &candidate->World().Registry().ctx() != &ctx))
        return std::unexpected("Campaign options belong to another session");
    if (!Preflight(candidate.get())) return std::unexpected("Incompatible campaign rule pipeline");
    if (candidate) {
        if (auto result = candidate->StartControl(m_runtime.get(), validate); !result) return result;
    } else if (validate) {
        if (auto result = validate(); !result) return result;
    }

    m_control.Unbind();
    Unpublish();
    m_runtime = std::move(candidate);
    if (m_runtime) {
        m_control.Bind(*m_runtime, combat, encounters);
        if (auto* active = Options()) ctx.emplace<ModOptions&>(*active);
    }
    return {};
}

void CampaignMods::PublishSnapshot(ModStateSnapshot& host) {
    if (m_runtime) (void)m_runtime->PublishSnapshot(host);
}

void CampaignMods::Release(entt::registry::context& ctx, ModStateSnapshot* host) noexcept {
    if (host && m_runtime) {
        try {
            *host = m_runtime->Snapshot();
        } catch (...) {
            core::LogEmit(core::LogChannel::Mods, core::LogLevel::Error, "Failed to capture mod saves on unload");
        }
    }
    m_control.Unbind();
    if (ctx.find<ModOptions>() == Options()) ctx.erase<ModOptions>();
    m_runtime.reset();
}

} // namespace bof3
