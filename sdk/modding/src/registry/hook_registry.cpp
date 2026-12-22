#include <engine/sim/events.hpp>
#include <engine/sim/luau_host.hpp>
#include <openbof/modding/hook_registry.hpp>

#include <algorithm>
#include <utility>

namespace openbof::modding {

HookGuard::HookGuard(HookRegistry* registry, Str hook_name, Str handler_id) noexcept
    : registry_(registry), registry_alive_(registry != nullptr ? registry->alive_ : std::weak_ptr<bool>{}),
      hook_name_(std::move(hook_name)), handler_id_(std::move(handler_id)) {}

HookGuard::HookGuard(std::weak_ptr<bool> registry_alive, HookRegistry* registry, Str hook_name, Str handler_id,
                     u64 token) noexcept
    : registry_(registry), registry_alive_(std::move(registry_alive)), hook_name_(std::move(hook_name)),
      handler_id_(std::move(handler_id)), token_(token) {}

HookGuard::~HookGuard() {
    reset();
}

HookGuard::HookGuard(HookGuard&& other) noexcept
    : registry_(std::exchange(other.registry_, nullptr)), registry_alive_(std::move(other.registry_alive_)),
      hook_name_(std::move(other.hook_name_)), handler_id_(std::move(other.handler_id_)),
      token_(std::exchange(other.token_, 0)) {}

HookGuard& HookGuard::operator=(HookGuard&& other) noexcept {
    if (this != &other) {
        reset();
        registry_ = std::exchange(other.registry_, nullptr);
        registry_alive_ = std::move(other.registry_alive_);
        hook_name_ = std::move(other.hook_name_);
        handler_id_ = std::move(other.handler_id_);
        token_ = std::exchange(other.token_, 0);
    }
    return *this;
}

void HookGuard::release() noexcept {
    registry_ = nullptr;
    registry_alive_.reset();
    hook_name_.clear();
    handler_id_.clear();
    token_ = 0;
}

void HookGuard::reset() {
    if (registry_ == nullptr) {
        return;
    }
    auto alive = registry_alive_.lock();
    if (alive) {
        if (token_ != 0) {
            (void)registry_->unregister_token(hook_name_, token_);
        } else {
            (void)registry_->unregister(hook_name_, handler_id_);
        }
    }
    release();
}

bool HookRegistry::unregister_token(StrView hook_name, u64 token) {
    const auto it = channels_.find(hook_name);
    if (it == channels_.end()) return false;
    return it->second->remove_token(token);
}

void HookRegistry::purge_channels() {
    auto drained = std::move(channels_);
    drained.clear();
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

Expected<void, Str> HookRegistry::bridge_luau_rule_pipeline(StrView hook_name, sim::RulePipelineRegistry& rules,
                                                            StrView pipeline_name, HookDescriptor desc) {
    if (pipeline_name.empty()) {
        return std::unexpected(Str{"pipeline_name must not be empty"});
    }
    const StrID pipe_id{pipeline_name};
    return register_dynamic(hook_name, std::move(desc),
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
                                const bool completed = rules.get_or_create<sim::LuauRuleContext>(pipe_id).execute(lctx);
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
    if (dispatch_depth_ != 0) return false;
    const auto it = channels_.find(hook_name);
    if (it == channels_.end()) return false;
    return it->second->remove_handler(handler_id);
}

bool HookRegistry::unregister(StrView hook_name, StrView mod_id, StrView handler_id) {
    if (dispatch_depth_ != 0) return false;
    const auto it = channels_.find(hook_name);
    if (it == channels_.end()) return false;
    return it->second->remove_handler(mod_id, handler_id);
}

usize HookRegistry::unregister_mod(StrView mod_id) {
    if (dispatch_depth_ != 0) return 0;
    usize removed = 0;
    for (auto& [_, ch] : channels_) {
        removed += ch->remove_mod(mod_id);
    }
    return removed;
}

bool HookRegistry::set_enabled(StrView hook_name, StrView handler_id, bool enabled) {
    if (dispatch_depth_ != 0) return false;
    const auto it = channels_.find(hook_name);
    if (it == channels_.end()) return false;
    return it->second->set_enabled(handler_id, enabled);
}

bool HookRegistry::set_enabled(StrView hook_name, StrView mod_id, StrView handler_id, bool enabled) {
    if (dispatch_depth_ != 0) return false;
    const auto it = channels_.find(hook_name);
    if (it == channels_.end()) return false;
    return it->second->set_enabled(mod_id, handler_id, enabled);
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
    if (dispatch_depth_ != 0) {
        for (auto& [_, ch] : channels_) {
            ch->clear_entries();
        }
        pending_clear_ = true;
        return;
    }
    pending_clear_ = false;
    purge_channels();
}

} // namespace openbof::modding
