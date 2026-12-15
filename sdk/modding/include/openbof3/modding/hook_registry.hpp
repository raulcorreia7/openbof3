#pragma once

// Declarative, typed, priority-ordered HookRegistry with error isolation, RAII guards,
// and seamless C++ <-> Luau RulePipeline interoperability.

#include <engine/sim/events.hpp>
#include <engine/sim/luau_host.hpp>
#include <openbof3/modding/prototype_registry.hpp>
#include <openbof3/sdk/types.hpp>

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <concepts>
#include <exception>
#include <functional>
#include <memory>
#include <typeindex>
#include <utility>
#include <vector>

namespace openbof3::sdk::modding {

enum class HookPhase : u8 {
    Before = 0,
    Main = 1,
    After = 2,
};

enum class HookControl : u8 {
    Continue = 0,
    Cancel = 1,   // Skips remaining Before/Main handlers; still notifies After observers.
    AbortAll = 2, // Stops dispatch immediately, including After observers.
};

struct HookDescriptor {
    Str id;
    Str mod_id = "native";
    HookPhase phase = HookPhase::Main;
    i32 priority = 0;
};

struct HookFailure {
    Str hook_name;
    Str handler_id;
    Str mod_id;
    Str message;
};

struct DispatchReport {
    usize executed_count = 0;
    bool cancelled = false;
    bool aborted = false;
    std::vector<HookFailure> failures;

    [[nodiscard]] bool ok() const noexcept { return failures.empty(); }
};

// Script-friendly dynamic hook payload shared across native C++ systems and Luau mods.
struct HookPayload {
    f64 value = 0.0;
    Str tag;
    PrototypeFieldMap fields;
    bool cancelled = false;
};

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
    [[nodiscard]] bool active() const noexcept { return registry_ != nullptr; }

private:
    HookRegistry* registry_ = nullptr;
    Str hook_name_;
    Str handler_id_;
};

class HookRegistry {
public:
    using DynamicHandler = std::function<Expected<HookControl, Str>(HookPayload&)>;
    using ErrorSink = std::function<void(const HookFailure&)>;

    HookRegistry() = default;
    HookRegistry(const HookRegistry&) = delete;
    HookRegistry& operator=(const HookRegistry&) = delete;

    template <class Ctx>
    [[nodiscard]] Expected<void, Str> register_hook(StrView hook_name, HookDescriptor desc,
                                                    std::function<Expected<HookControl, Str>(Ctx&)> fn) {
        if (hook_name.empty()) return std::unexpected(Str{"hook_name must not be empty"});
        if (desc.id.empty()) return std::unexpected(Str{"handler id must not be empty"});
        if (!fn) return std::unexpected(Str{"handler function must not be empty"});

        auto ch = get_or_create_channel<Ctx>(hook_name);
        if (!ch) return std::unexpected(std::move(ch.error()));

        (*ch)->upsert(std::move(desc), ++next_seq_, std::move(fn));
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
        Str id_copy = desc.id;
        auto res = register_hook<Ctx>(hook_name, std::move(desc), std::move(fn));
        if (!res) return std::unexpected(std::move(res.error()));
        return HookGuard{this, Str(hook_name), std::move(id_copy)};
    }

    template <class Ctx> [[nodiscard]] Expected<DispatchReport, Str> dispatch(StrView hook_name, Ctx& ctx) {
        const auto it = channels_.find(hook_name);
        if (it == channels_.end()) {
            return DispatchReport{};
        }
        if (it->second->type() != std::type_index(typeid(Ctx))) {
            return std::unexpected(Str{"hook '"} + Str(hook_name) + "' dispatched with mismatched context type");
        }
        auto* ch = static_cast<TypedChannel<Ctx>*>(it->second.get());
        return ch->dispatch(hook_name, ctx, fault_limit_, error_sink_);
    }

    // Dynamic payload hooks usable by both native C++ and Luau scripts.
    [[nodiscard]] Expected<void, Str> register_dynamic(StrView hook_name, HookDescriptor desc, DynamicHandler fn);
    [[nodiscard]] DispatchReport dispatch_dynamic(StrView hook_name, HookPayload& payload);

    // Bridges an engine::sim::RulePipeline<LuauRuleContext> (e.g. rules added by control.luau) into HookRegistry.
    [[nodiscard]] Expected<void, Str>
    bridge_luau_rule_pipeline(StrView hook_name, engine::sim::RulePipelineRegistry& rules, StrView pipeline_name,
                              HookDescriptor desc = {"luau_rule_bridge", "luau", HookPhase::Main, 0});

    bool unregister(StrView hook_name, StrView handler_id);
    usize unregister_mod(StrView mod_id);
    bool set_enabled(StrView hook_name, StrView handler_id, bool enabled);

    [[nodiscard]] usize handler_count(StrView hook_name) const noexcept;
    [[nodiscard]] std::vector<Str> hook_names() const;

    void set_error_sink(ErrorSink sink) { error_sink_ = std::move(sink); }
    void set_fault_limit(u32 max_consecutive_failures) noexcept { fault_limit_ = max_consecutive_failures; }
    void clear();

private:
    struct IChannel {
        virtual ~IChannel() = default;
        [[nodiscard]] virtual std::type_index type() const noexcept = 0;
        virtual bool remove_handler(StrView handler_id) = 0;
        virtual usize remove_mod(StrView mod_id) = 0;
        virtual bool set_enabled(StrView handler_id, bool enabled) = 0;
        [[nodiscard]] virtual usize size() const noexcept = 0;
    };

    template <class Ctx> struct TypedChannel final : IChannel {
        using Fn = std::function<Expected<HookControl, Str>(Ctx&)>;

        struct Entry {
            HookDescriptor desc;
            u64 seq = 0;
            bool enabled = true;
            u32 consecutive_failures = 0;
            Fn fn;
        };

        std::vector<Entry> entries;
        bool dirty = false;

        [[nodiscard]] std::type_index type() const noexcept override { return std::type_index(typeid(Ctx)); }

        void upsert(HookDescriptor desc, u64 seq, Fn fn) {
            remove_handler(desc.id);
            entries.push_back(Entry{std::move(desc), seq, true, 0, std::move(fn)});
            dirty = true;
        }

        bool remove_handler(StrView handler_id) override {
            const auto it =
                std::find_if(entries.begin(), entries.end(), [&](const Entry& e) { return e.desc.id == handler_id; });
            if (it == entries.end()) return false;
            entries.erase(it);
            return true;
        }

        usize remove_mod(StrView mod_id) override {
            const usize before = entries.size();
            std::erase_if(entries, [&](const Entry& e) { return e.desc.mod_id == mod_id; });
            return before - entries.size();
        }

        bool set_enabled(StrView handler_id, bool enabled) override {
            const auto it =
                std::find_if(entries.begin(), entries.end(), [&](const Entry& e) { return e.desc.id == handler_id; });
            if (it == entries.end()) return false;
            it->enabled = enabled;
            if (enabled) it->consecutive_failures = 0;
            return true;
        }

        [[nodiscard]] usize size() const noexcept override { return entries.size(); }

        void ensure_sorted() {
            if (!dirty) return;
            std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
                if (a.desc.phase != b.desc.phase) {
                    return static_cast<u8>(a.desc.phase) < static_cast<u8>(b.desc.phase);
                }
                if (a.desc.priority != b.desc.priority) {
                    return a.desc.priority < b.desc.priority;
                }
                return a.seq < b.seq;
            });
            dirty = false;
        }

        DispatchReport dispatch(StrView hook_name, Ctx& ctx, u32 fault_limit, const ErrorSink& error_sink) {
            ensure_sorted();
            DispatchReport report{};

            for (Entry& entry : entries) {
                if (!entry.enabled) continue;
                if (report.aborted) break;
                if (report.cancelled && entry.desc.phase != HookPhase::After) continue;

                ++report.executed_count;
                try {
                    auto res = entry.fn(ctx);
                    if (!res) {
                        record_failure(hook_name, entry, res.error(), fault_limit, error_sink, report);
                        continue;
                    }
                    entry.consecutive_failures = 0;
                    if (*res == HookControl::Cancel) {
                        report.cancelled = true;
                    } else if (*res == HookControl::AbortAll) {
                        report.cancelled = true;
                        report.aborted = true;
                        break;
                    }
                } catch (const std::exception& ex) {
                    record_failure(hook_name, entry, ex.what(), fault_limit, error_sink, report);
                } catch (...) {
                    record_failure(hook_name, entry, "unknown non-standard exception", fault_limit, error_sink, report);
                }
            }
            return report;
        }

        static void record_failure(StrView hook_name, Entry& entry, StrView msg, u32 fault_limit,
                                   const ErrorSink& error_sink, DispatchReport& report) {
            ++entry.consecutive_failures;
            if (fault_limit > 0 && entry.consecutive_failures >= fault_limit) {
                entry.enabled = false;
            }
            HookFailure fail{Str(hook_name), entry.desc.id, entry.desc.mod_id, Str(msg)};
            if (error_sink) error_sink(fail);
            report.failures.push_back(std::move(fail));
        }
    };

    struct TransparentStrHash {
        using is_transparent = void;
        using is_avalanching = void;
        [[nodiscard]] u64 operator()(StrView sv) const noexcept { return ankerl::unordered_dense::hash<StrView>{}(sv); }
    };
    struct TransparentStrEqual {
        using is_transparent = void;
        [[nodiscard]] bool operator()(StrView a, StrView b) const noexcept { return a == b; }
    };

    template <class Ctx> Expected<TypedChannel<Ctx>*, Str> get_or_create_channel(StrView hook_name) {
        const auto it = channels_.find(hook_name);
        if (it == channels_.end()) {
            auto ch = std::make_unique<TypedChannel<Ctx>>();
            auto* raw = ch.get();
            channels_.emplace(Str(hook_name), std::move(ch));
            return raw;
        }
        if (it->second->type() != std::type_index(typeid(Ctx))) {
            return std::unexpected(Str{"hook '"} + Str(hook_name) +
                                   "' already registered with a different context type");
        }
        return static_cast<TypedChannel<Ctx>*>(it->second.get());
    }

    ankerl::unordered_dense::map<Str, std::unique_ptr<IChannel>, TransparentStrHash, TransparentStrEqual> channels_;
    ErrorSink error_sink_;
    u64 next_seq_ = 0;
    u32 fault_limit_ = 0;
};

} // namespace openbof3::sdk::modding
