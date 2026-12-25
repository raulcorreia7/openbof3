#include <engine/sim/events.hpp>
#include <engine/sim/luau_host.hpp>
#include <openbof/modding/hook_registry.hpp>

#include <algorithm>
#include <utility>

namespace openbof::modding {

HookGuard::HookGuard(HookRegistry* registry, Str hook_name, Str handler_id) noexcept
    : m_registry(registry), m_registry_alive(registry != nullptr ? registry->m_alive : std::weak_ptr<bool>{}),
      m_hook_name(std::move(hook_name)), m_handler_id(std::move(handler_id)) {}

HookGuard::HookGuard(std::weak_ptr<bool> registry_alive, HookRegistry* registry, Str hook_name, Str handler_id,
                     u64 token) noexcept
    : m_registry(registry), m_registry_alive(std::move(registry_alive)), m_hook_name(std::move(hook_name)),
      m_handler_id(std::move(handler_id)), m_token(token) {}

HookGuard::~HookGuard() {
    Reset();
}

HookGuard::HookGuard(HookGuard&& other) noexcept
    : m_registry(std::exchange(other.m_registry, nullptr)), m_registry_alive(std::move(other.m_registry_alive)),
      m_hook_name(std::move(other.m_hook_name)), m_handler_id(std::move(other.m_handler_id)),
      m_token(std::exchange(other.m_token, 0)) {}

HookGuard& HookGuard::operator=(HookGuard&& other) noexcept {
    if (this != &other) {
        Reset();
        m_registry = std::exchange(other.m_registry, nullptr);
        m_registry_alive = std::move(other.m_registry_alive);
        m_hook_name = std::move(other.m_hook_name);
        m_handler_id = std::move(other.m_handler_id);
        m_token = std::exchange(other.m_token, 0);
    }
    return *this;
}

void HookGuard::Release() noexcept {
    m_registry = nullptr;
    m_registry_alive.reset();
    m_hook_name.clear();
    m_handler_id.clear();
    m_token = 0;
}

void HookGuard::Reset() {
    if (m_registry == nullptr) {
        return;
    }
    auto alive = m_registry_alive.lock();
    if (alive) {
        if (m_token != 0) {
            (void)m_registry->UnregisterToken(m_hook_name, m_token);
        } else {
            (void)m_registry->Unregister(m_hook_name, m_handler_id);
        }
    }
    Release();
}

bool HookRegistry::UnregisterToken(StrView hook_name, u64 token) {
    const auto it = m_channels.find(hook_name);
    if (it == m_channels.end()) return false;
    return it->second->RemoveToken(token);
}

void HookRegistry::PurgeChannels() {
    auto drained = std::move(m_channels);
    drained.clear();
}

Expected<void, Str> HookRegistry::RegisterDynamic(StrView hook_name, HookDescriptor desc, DynamicHandler fn) {
    return RegisterHook<HookPayload>(hook_name, std::move(desc), std::move(fn));
}

DispatchReport HookRegistry::DispatchDynamic(StrView hook_name, HookPayload& payload) {
    auto res = Dispatch<HookPayload>(hook_name, payload);
    if (!res) {
        DispatchReport report{};
        report.failures.push_back(HookFailure{Str(hook_name), {}, {}, std::move(res.error())});
        return report;
    }
    if (res->cancelled) {
        payload.cancelled = true;
    }
    return std::move(*res);
}

Expected<void, Str> HookRegistry::BridgeLuauRulePipeline(StrView hook_name, sim::RulePipelineRegistry& rules,
                                                         StrView pipeline_name, HookDescriptor desc) {
    if (pipeline_name.empty()) {
        return std::unexpected(Str{"pipeline_name must not be empty"});
    }
    const StrID pipe_id{pipeline_name};
    return RegisterDynamic(hook_name, std::move(desc),
                           [&rules, pipe_id](HookPayload& payload) -> Expected<HookControl, Str> {
                               sim::LuauRuleContext lctx{};
                               lctx.value = payload.value;
                               lctx.tag = payload.tag;
                               for (const auto& [k, v] : payload.fields) {
                                   if (const auto* fv = std::get_if<f64>(&v)) {
                                       lctx.params.insert_or_assign(k, *fv);
                                   } else if (const auto* iv = std::get_if<i64>(&v)) {
                                       lctx.params.insert_or_assign(k, static_cast<f64>(*iv));
                                   }
                               }
                               const bool completed = rules.GetOrCreate<sim::LuauRuleContext>(pipe_id).Execute(lctx);
                               payload.value = lctx.value;
                               payload.tag = Str(lctx.tag.View());
                               for (const auto& [k, v] : lctx.params) {
                                   payload.fields.insert_or_assign(k, PrototypeValue{v});
                               }
                               if (!completed) {
                                   payload.cancelled = true;
                                   return HookControl::Cancel;
                               }
                               return HookControl::Continue;
                           });
}

bool HookRegistry::Unregister(StrView hook_name, StrView handler_id) {
    if (m_dispatch_depth != 0) return false;
    const auto it = m_channels.find(hook_name);
    if (it == m_channels.end()) return false;
    return it->second->RemoveHandler(handler_id);
}

bool HookRegistry::Unregister(StrView hook_name, StrView mod_id, StrView handler_id) {
    if (m_dispatch_depth != 0) return false;
    const auto it = m_channels.find(hook_name);
    if (it == m_channels.end()) return false;
    return it->second->RemoveHandler(mod_id, handler_id);
}

usize HookRegistry::UnregisterMod(StrView mod_id) {
    if (m_dispatch_depth != 0) return 0;
    usize removed = 0;
    for (auto& [_, ch] : m_channels) {
        removed += ch->RemoveMod(mod_id);
    }
    return removed;
}

usize HookRegistry::UnregisterModBefore(StrView mod_id, u64 max_token) {
    if (m_dispatch_depth != 0) return 0;
    usize removed = 0;
    for (auto& [_, ch] : m_channels) {
        usize ch_removed = 0;
        for (auto& entry : ch->entries) {
            if (entry != nullptr && entry->alive && entry->desc.mod_id == mod_id && entry->token <= max_token) {
                entry->alive = false;
                ++ch_removed;
            }
        }
        if (ch_removed != 0) {
            ch->Compact();
            removed += ch_removed;
        }
    }
    return removed;
}

usize HookRegistry::UnregisterModAfter(StrView mod_id, u64 min_token) {
    if (m_dispatch_depth != 0) return 0;
    usize removed = 0;
    for (auto& [_, ch] : m_channels) {
        usize ch_removed = 0;
        for (auto& entry : ch->entries) {
            if (entry != nullptr && entry->alive && entry->desc.mod_id == mod_id && entry->token > min_token) {
                entry->alive = false;
                ++ch_removed;
            }
        }
        if (ch_removed != 0) {
            ch->Compact();
            removed += ch_removed;
        }
    }
    return removed;
}

bool HookRegistry::SetEnabled(StrView hook_name, StrView handler_id, bool enabled) {
    if (m_dispatch_depth != 0) return false;
    const auto it = m_channels.find(hook_name);
    if (it == m_channels.end()) return false;
    return it->second->SetEnabled(handler_id, enabled);
}

bool HookRegistry::SetEnabled(StrView hook_name, StrView mod_id, StrView handler_id, bool enabled) {
    if (m_dispatch_depth != 0) return false;
    const auto it = m_channels.find(hook_name);
    if (it == m_channels.end()) return false;
    return it->second->SetEnabled(mod_id, handler_id, enabled);
}

usize HookRegistry::HandlerCount(StrView hook_name) const noexcept {
    const auto it = m_channels.find(hook_name);
    return it != m_channels.end() ? it->second->size() : 0u;
}

std::vector<Str> HookRegistry::HookNames() const {
    std::vector<Str> names;
    names.reserve(m_channels.size());
    for (const auto& [name, _] : m_channels) {
        names.push_back(name);
    }
    std::ranges::sort(names);
    return names;
}

void HookRegistry::clear() {
    if (m_dispatch_depth != 0) {
        for (auto& [_, ch] : m_channels) {
            ch->ClearEntries();
        }
        m_pending_clear = true;
        return;
    }
    m_pending_clear = false;
    PurgeChannels();
}

} // namespace openbof::modding
