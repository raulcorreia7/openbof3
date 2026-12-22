#pragma once

// Declarative, typed, priority-ordered HookRegistry with error isolation, RAII guards,
// and seamless C++ <-> Luau RulePipeline interoperability.

#include <openbof/modding/hook_channel.hpp>
#include <openbof/modding/hook_types.hpp>
#include <openbof/modding/string_map.hpp>

#include <concepts>
#include <functional>
#include <memory>
#include <typeindex>
#include <utility>
#include <vector>

namespace sim {
class RulePipelineRegistry;
}

namespace openbof::modding {

class HookRegistry;

class HookGuard {
public:
    HookGuard() = default;
    HookGuard(HookRegistry* registry, Str hook_name, Str handler_id) noexcept;
    ~HookGuard();

    HookGuard(const HookGuard&) = delete;
    HookGuard& operator=(const HookGuard&) = delete;
    HookGuard(HookGuard&& other) noexcept;
    HookGuard& operator=(HookGuard&& other) noexcept;

    void release() noexcept;
    void reset();
    [[nodiscard]] bool active() const noexcept { return registry_ != nullptr && !registry_alive_.expired(); }

private:
    friend class HookRegistry;

    HookGuard(std::weak_ptr<bool> registry_alive, HookRegistry* registry, Str hook_name, Str handler_id,
              u64 token) noexcept;

    HookRegistry* registry_ = nullptr;
    std::weak_ptr<bool> registry_alive_;
    Str hook_name_;
    Str handler_id_;
    u64 token_ = 0;
};

class HookRegistry {
public:
    using DynamicHandler = DynamicHookHandler;
    using ErrorSink = HookErrorSink;

    HookRegistry() = default;
    ~HookRegistry() { alive_.reset(); }
    HookRegistry(const HookRegistry&) = delete;
    HookRegistry& operator=(const HookRegistry&) = delete;

    template <class Ctx>
    [[nodiscard]] Expected<void, Str> register_hook(StrView hook_name, HookDescriptor desc,
                                                    std::function<Expected<HookControl, Str>(Ctx&)> fn) {
        auto token = register_hook_with_token<Ctx>(hook_name, std::move(desc), std::move(fn));
        if (!token) return std::unexpected(std::move(token.error()));
        return {};
    }

    template <class Ctx, class Fn>
        requires std::invocable<Fn&, Ctx&> && std::same_as<std::invoke_result_t<Fn&, Ctx&>, void>
    [[nodiscard]] Expected<void, Str> register_hook(StrView hook_name, HookDescriptor desc, Fn fn) {
        std::function<Expected<HookControl, Str>(Ctx&)> wrapped =
            [cb = std::move(fn)](Ctx& ctx) mutable -> Expected<HookControl, Str> {
            cb(ctx);
            return HookControl::Continue;
        };
        return register_hook<Ctx>(hook_name, std::move(desc), std::move(wrapped));
    }

    template <class Ctx>
    [[nodiscard]] Expected<HookGuard, Str> register_scoped(StrView hook_name, HookDescriptor desc,
                                                           std::function<Expected<HookControl, Str>(Ctx&)> fn) {
        Str hook_copy(hook_name);
        Str id_copy = desc.id;
        auto token = register_hook_with_token<Ctx>(hook_name, std::move(desc), std::move(fn));
        if (!token) return std::unexpected(std::move(token.error()));
        return HookGuard{std::weak_ptr<bool>{alive_}, this, std::move(hook_copy), std::move(id_copy), *token};
    }

    template <class Ctx> [[nodiscard]] Expected<DispatchReport, Str> dispatch(StrView hook_name, Ctx& ctx) {
        if (dispatch_depth_ == 0 && pending_clear_) {
            pending_clear_ = false;
            purge_channels();
        }
        const auto it = channels_.find(hook_name);
        if (it == channels_.end()) {
            return DispatchReport{};
        }
        if (it->second->type() != std::type_index(typeid(Ctx))) {
            return std::unexpected(Str{"hook '"} + Str(hook_name) + "' dispatched with mismatched context type");
        }
        auto* ch = static_cast<detail::TypedHookChannel<Ctx>*>(it->second.get());
        DispatchReport report;
        {
            struct DepthGuard {
                usize& depth;
                explicit DepthGuard(usize& d) noexcept : depth(d) { ++depth; }
                ~DepthGuard() { --depth; }
            } guard{dispatch_depth_};
            report = ch->dispatch(hook_name, ctx, fault_limit_, error_sink_);
        }
        if (dispatch_depth_ == 0 && pending_clear_) {
            pending_clear_ = false;
            purge_channels();
        }
        return report;
    }

    // Dynamic payload hooks usable by both native C++ and Luau scripts.
    [[nodiscard]] Expected<void, Str> register_dynamic(StrView hook_name, HookDescriptor desc, DynamicHandler fn);
    [[nodiscard]] DispatchReport dispatch_dynamic(StrView hook_name, HookPayload& payload);

    // Bridges an sim::RulePipeline<LuauRuleContext> (e.g. rules added by control.luau) into HookRegistry.
    [[nodiscard]] Expected<void, Str>
    bridge_luau_rule_pipeline(StrView hook_name, sim::RulePipelineRegistry& rules, StrView pipeline_name,
                              HookDescriptor desc = {"luau_rule_bridge", "luau", HookPhase::Main, 0});

    // Handler identity is (mod_id, handler_id); the id-only overloads fail when ambiguous.
    bool unregister(StrView hook_name, StrView handler_id);
    bool unregister(StrView hook_name, StrView mod_id, StrView handler_id);
    bool unregister(StrView hook_name, const HookDescriptor& identity) {
        return unregister(hook_name, identity.mod_id, identity.id);
    }
    usize unregister_mod(StrView mod_id);
    bool set_enabled(StrView hook_name, StrView handler_id, bool enabled);
    bool set_enabled(StrView hook_name, StrView mod_id, StrView handler_id, bool enabled);
    bool set_enabled(StrView hook_name, const HookDescriptor& identity, bool enabled) {
        return set_enabled(hook_name, identity.mod_id, identity.id, enabled);
    }

    [[nodiscard]] usize handler_count(StrView hook_name) const noexcept;
    [[nodiscard]] std::vector<Str> hook_names() const;

    void set_error_sink(ErrorSink sink) { error_sink_ = std::move(sink); }
    void set_fault_limit(u32 max_consecutive_failures) noexcept { fault_limit_ = max_consecutive_failures; }
    void clear();

private:
    template <class Ctx>
    [[nodiscard]] Expected<u64, Str> register_hook_with_token(StrView hook_name, HookDescriptor desc,
                                                              std::function<Expected<HookControl, Str>(Ctx&)> fn) {
        if (hook_name.empty()) return std::unexpected(Str{"hook_name must not be empty"});
        if (desc.id.empty()) return std::unexpected(Str{"handler id must not be empty"});
        if (!fn) return std::unexpected(Str{"handler function must not be empty"});
        if (dispatch_depth_ != 0) {
            return std::unexpected(Str{"hook '"} + Str(hook_name) + "' cannot be registered during dispatch");
        }

        auto ch = get_or_create_channel<Ctx>(hook_name);
        if (!ch) return std::unexpected(std::move(ch.error()));
        const u64 token = ++next_token_;
        (*ch)->upsert(std::move(desc), token, std::move(fn));
        return token;
    }

    template <class Ctx> Expected<detail::TypedHookChannel<Ctx>*, Str> get_or_create_channel(StrView hook_name) {
        const auto it = channels_.find(hook_name);
        if (it == channels_.end()) {
            auto ch = std::make_unique<detail::TypedHookChannel<Ctx>>();
            auto* raw = ch.get();
            channels_.emplace(Str(hook_name), std::move(ch));
            return raw;
        }
        if (it->second->type() != std::type_index(typeid(Ctx))) {
            return std::unexpected(Str{"hook '"} + Str(hook_name) +
                                   "' already registered with a different context type");
        }
        return static_cast<detail::TypedHookChannel<Ctx>*>(it->second.get());
    }

    bool unregister_token(StrView hook_name, u64 token);
    void purge_channels();

    StringMap<std::unique_ptr<detail::HookChannelBase>> channels_;
    ErrorSink error_sink_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    u64 next_token_ = 0;
    u32 fault_limit_ = 0;
    usize dispatch_depth_ = 0;
    bool pending_clear_ = false;

    friend class HookGuard;
};

} // namespace openbof::modding
