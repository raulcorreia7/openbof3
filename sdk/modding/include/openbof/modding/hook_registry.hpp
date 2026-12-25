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

    void Release() noexcept;
    void Reset();
    [[nodiscard]] bool Active() const noexcept { return m_registry != nullptr && !m_registry_alive.expired(); }

private:
    friend class HookRegistry;

    HookGuard(std::weak_ptr<bool> registry_alive, HookRegistry* registry, Str hook_name, Str handler_id,
              u64 token) noexcept;

    HookRegistry* m_registry = nullptr;
    std::weak_ptr<bool> m_registry_alive;
    Str m_hook_name;
    Str m_handler_id;
    u64 m_token = 0;
};

class HookRegistry {
public:
    using DynamicHandler = DynamicHookHandler;
    using ErrorSink = HookErrorSink;

    HookRegistry() = default;
    ~HookRegistry() { m_alive.reset(); }
    HookRegistry(const HookRegistry&) = delete;
    HookRegistry& operator=(const HookRegistry&) = delete;

    template <class Ctx>
    [[nodiscard]] Expected<void, Str> RegisterHook(StrView hook_name, HookDescriptor desc,
                                                   std::function<Expected<HookControl, Str>(Ctx&)> fn) {
        auto token = RegisterHookWithToken<Ctx>(hook_name, std::move(desc), std::move(fn));
        if (!token) return std::unexpected(std::move(token.error()));
        return {};
    }

    template <class Ctx, class Fn>
        requires std::invocable<Fn&, Ctx&> && std::same_as<std::invoke_result_t<Fn&, Ctx&>, void>
    [[nodiscard]] Expected<void, Str> RegisterHook(StrView hook_name, HookDescriptor desc, Fn fn) {
        std::function<Expected<HookControl, Str>(Ctx&)> wrapped =
            [cb = std::move(fn)](Ctx& ctx) mutable -> Expected<HookControl, Str> {
            cb(ctx);
            return HookControl::Continue;
        };
        return RegisterHook<Ctx>(hook_name, std::move(desc), std::move(wrapped));
    }

    template <class Ctx>
    [[nodiscard]] Expected<HookGuard, Str> RegisterScoped(StrView hook_name, HookDescriptor desc,
                                                          std::function<Expected<HookControl, Str>(Ctx&)> fn) {
        Str hook_copy(hook_name);
        Str id_copy = desc.id;
        auto token = RegisterHookWithToken<Ctx>(hook_name, std::move(desc), std::move(fn));
        if (!token) return std::unexpected(std::move(token.error()));
        return HookGuard{std::weak_ptr<bool>{m_alive}, this, std::move(hook_copy), std::move(id_copy), *token};
    }

    template <class Ctx> [[nodiscard]] Expected<DispatchReport, Str> Dispatch(StrView hook_name, Ctx& ctx) {
        if (m_dispatch_depth == 0 && m_pending_clear) {
            m_pending_clear = false;
            PurgeChannels();
        }
        const auto it = m_channels.find(hook_name);
        if (it == m_channels.end()) {
            return DispatchReport{};
        }
        if (it->second->Type() != std::type_index(typeid(Ctx))) {
            return std::unexpected(Str{"hook '"} + Str(hook_name) + "' dispatched with mismatched context type");
        }
        auto* ch = static_cast<detail::TypedHookChannel<Ctx>*>(it->second.get());
        DispatchReport report;
        {
            struct DepthGuard {
                usize& depth;
                explicit DepthGuard(usize& d) noexcept : depth(d) { ++depth; }
                ~DepthGuard() { --depth; }
            } guard{m_dispatch_depth};
            report = ch->Dispatch(hook_name, ctx, m_fault_limit, m_error_sink);
        }
        if (m_dispatch_depth == 0 && m_pending_clear) {
            m_pending_clear = false;
            PurgeChannels();
        }
        return report;
    }

    // Dynamic payload hooks usable by both native C++ and Luau scripts.
    [[nodiscard]] Expected<void, Str> RegisterDynamic(StrView hook_name, HookDescriptor desc, DynamicHandler fn);
    [[nodiscard]] DispatchReport DispatchDynamic(StrView hook_name, HookPayload& payload);

    // Bridges an sim::RulePipeline<LuauRuleContext> (e.g. rules added by control.luau) into HookRegistry.
    [[nodiscard]] Expected<void, Str>
    BridgeLuauRulePipeline(StrView hook_name, sim::RulePipelineRegistry& rules, StrView pipeline_name,
                           HookDescriptor desc = {"luau_rule_bridge", "luau", HookPhase::Main, 0});

    // Handler identity is (mod_id, handler_id); the id-only overloads fail when ambiguous.
    bool Unregister(StrView hook_name, StrView handler_id);
    bool Unregister(StrView hook_name, StrView mod_id, StrView handler_id);
    bool Unregister(StrView hook_name, const HookDescriptor& identity) {
        return Unregister(hook_name, identity.mod_id, identity.id);
    }
    usize UnregisterMod(StrView mod_id);
    [[nodiscard]] u64 CurrentToken() const noexcept { return m_next_token; }
    usize UnregisterModBefore(StrView mod_id, u64 max_token);
    usize UnregisterModAfter(StrView mod_id, u64 min_token);
    bool SetEnabled(StrView hook_name, StrView handler_id, bool enabled);
    bool SetEnabled(StrView hook_name, StrView mod_id, StrView handler_id, bool enabled);
    bool SetEnabled(StrView hook_name, const HookDescriptor& identity, bool enabled) {
        return SetEnabled(hook_name, identity.mod_id, identity.id, enabled);
    }

    [[nodiscard]] usize HandlerCount(StrView hook_name) const noexcept;
    [[nodiscard]] std::vector<Str> HookNames() const;

    void SetErrorSink(ErrorSink sink) { m_error_sink = std::move(sink); }
    void SetFaultLimit(u32 max_consecutive_failures) noexcept { m_fault_limit = max_consecutive_failures; }
    void clear();

private:
    template <class Ctx>
    [[nodiscard]] Expected<u64, Str> RegisterHookWithToken(StrView hook_name, HookDescriptor desc,
                                                           std::function<Expected<HookControl, Str>(Ctx&)> fn) {
        if (hook_name.empty()) return std::unexpected(Str{"hook_name must not be empty"});
        if (desc.id.empty()) return std::unexpected(Str{"handler id must not be empty"});
        if (!fn) return std::unexpected(Str{"handler function must not be empty"});
        if (m_dispatch_depth != 0) {
            return std::unexpected(Str{"hook '"} + Str(hook_name) + "' cannot be registered during dispatch");
        }

        auto ch = GetOrCreateChannel<Ctx>(hook_name);
        if (!ch) return std::unexpected(std::move(ch.error()));
        const u64 token = ++m_next_token;
        (*ch)->Upsert(std::move(desc), token, std::move(fn));
        return token;
    }

    template <class Ctx> Expected<detail::TypedHookChannel<Ctx>*, Str> GetOrCreateChannel(StrView hook_name) {
        const auto it = m_channels.find(hook_name);
        if (it == m_channels.end()) {
            auto ch = std::make_unique<detail::TypedHookChannel<Ctx>>();
            auto* raw = ch.get();
            m_channels.emplace(Str(hook_name), std::move(ch));
            return raw;
        }
        if (it->second->Type() != std::type_index(typeid(Ctx))) {
            return std::unexpected(Str{"hook '"} + Str(hook_name) +
                                   "' already registered with a different context type");
        }
        return static_cast<detail::TypedHookChannel<Ctx>*>(it->second.get());
    }

    bool UnregisterToken(StrView hook_name, u64 token);
    void PurgeChannels();

    StringMap<std::unique_ptr<detail::HookChannelBase>> m_channels;
    ErrorSink m_error_sink;
    std::shared_ptr<bool> m_alive = std::make_shared<bool>(true);
    u64 m_next_token = 0;
    u32 m_fault_limit = 0;
    usize m_dispatch_depth = 0;
    bool m_pending_clear = false;

    friend class HookGuard;
};

} // namespace openbof::modding
