#include <engine/sim/events.hpp>
#include <engine/sim/luau_host.hpp>
#include <openbof3/modding/hook_registry.hpp>

#include <algorithm>
#include <utility>

namespace openbof3::sdk::modding {

HookGuard::HookGuard(HookRegistry* registry, Str hook_name, Str handler_id) noexcept
    : registry_(registry), hook_name_(std::move(hook_name)), handler_id_(std::move(handler_id)) {}

HookGuard::~HookGuard() {
    reset();
}

HookGuard::HookGuard(HookGuard&& other) noexcept
    : registry_(std::exchange(other.registry_, nullptr)), hook_name_(std::move(other.hook_name_)),
      handler_id_(std::move(other.handler_id_)) {}

HookGuard& HookGuard::operator=(HookGuard&& other) noexcept {
    if (this != &other) {
        reset();
        registry_ = std::exchange(other.registry_, nullptr);
        hook_name_ = std::move(other.hook_name_);
        handler_id_ = std::move(other.handler_id_);
    }
    return *this;
}

void HookGuard::release() noexcept {
    registry_ = nullptr;
    hook_name_.clear();
    handler_id_.clear();
}

void HookGuard::reset() {
    if (registry_ != nullptr) {
        (void)registry_->unregister(hook_name_, handler_id_);
        release();
    }
}

Expected<void, Str> HookRegistry::register_dynamic(StrView hook_name, HookDescriptor desc, DynamicHandler fn) {
    return register_hook<HookPayload>(hook_name, std::move(desc), std::move(fn));
}

DispatchReport HookRegistry::dispatch_dynamic(StrView hook_name, HookPayload& payload) {
    auto res = dispatch<HookPayload>(hook_name, payload);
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

Expected<void, Str> HookRegistry::bridge_luau_rule_pipeline(StrView hook_name, engine::sim::RulePipelineRegistry& rules,
                                                            StrView pipeline_name, HookDescriptor desc) {
    if (pipeline_name.empty()) {
        return std::unexpected(Str{"pipeline_name must not be empty"});
    }
    const StrId pipe_id{pipeline_name};
    return register_dynamic(
        hook_name, std::move(desc), [&rules, pipe_id](HookPayload& payload) -> Expected<HookControl, Str> {
            engine::sim::LuauRuleContext lctx{};
            lctx.value = payload.value;
            lctx.tag = payload.tag;
            for (const auto& [k, v] : payload.fields) {
                if (const auto* fv = std::get_if<f64>(&v)) {
                    lctx.params.insert_or_assign(k, *fv);
                } else if (const auto* iv = std::get_if<i64>(&v)) {
                    lctx.params.insert_or_assign(k, static_cast<f64>(*iv));
                }
            }
            const bool completed = rules.get_or_create<engine::sim::LuauRuleContext>(pipe_id).execute(lctx);
            payload.value = lctx.value;
            payload.tag = std::move(lctx.tag);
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

bool HookRegistry::unregister(StrView hook_name, StrView handler_id) {
    const auto it = channels_.find(hook_name);
    if (it == channels_.end()) return false;
    return it->second->remove_handler(handler_id);
}

usize HookRegistry::unregister_mod(StrView mod_id) {
    usize removed = 0;
    for (auto& [_, ch] : channels_) {
        removed += ch->remove_mod(mod_id);
    }
    return removed;
}

bool HookRegistry::set_enabled(StrView hook_name, StrView handler_id, bool enabled) {
    const auto it = channels_.find(hook_name);
    if (it == channels_.end()) return false;
    return it->second->set_enabled(handler_id, enabled);
}

usize HookRegistry::handler_count(StrView hook_name) const noexcept {
    const auto it = channels_.find(hook_name);
    return it != channels_.end() ? it->second->size() : 0u;
}

std::vector<Str> HookRegistry::hook_names() const {
    std::vector<Str> names;
    names.reserve(channels_.size());
    for (const auto& [name, _] : channels_) {
        names.push_back(name);
    }
    std::ranges::sort(names);
    return names;
}

void HookRegistry::clear() {
    channels_.clear();
}

} // namespace openbof3::sdk::modding
