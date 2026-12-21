#pragma once

// Declarative, typed, priority-ordered HookRegistry with error isolation, RAII guards,
// and seamless C++ <-> Luau RulePipeline interoperability.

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

namespace engine::sim {
class RulePipelineRegistry;
}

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
    using DynamicHandler = std::function<Expected<HookControl, Str>(HookPayload&)>;
    using ErrorSink = std::function<void(const HookFailure&)>;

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
        auto* ch = static_cast<TypedChannel<Ctx>*>(it->second.get());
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

    // Bridges an engine::sim::RulePipeline<LuauRuleContext> (e.g. rules added by control.luau) into HookRegistry.
    [[nodiscard]] Expected<void, Str>
    bridge_luau_rule_pipeline(StrView hook_name, engine::sim::RulePipelineRegistry& rules, StrView pipeline_name,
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

    struct IChannel {
        virtual ~IChannel() = default;
        [[nodiscard]] virtual std::type_index type() const noexcept = 0;
        virtual bool remove_handler(StrView handler_id) = 0;
        virtual bool remove_handler(StrView mod_id, StrView handler_id) = 0;
        virtual bool remove_token(u64 token) = 0;
        virtual usize remove_mod(StrView mod_id) = 0;
        virtual bool set_enabled(StrView handler_id, bool enabled) = 0;
        virtual bool set_enabled(StrView mod_id, StrView handler_id, bool enabled) = 0;
        virtual void clear_entries() = 0;
        [[nodiscard]] virtual usize size() const noexcept = 0;
    };

    template <class Ctx> struct TypedChannel final : IChannel {
        using Fn = std::function<Expected<HookControl, Str>(Ctx&)>;

        struct Entry {
            HookDescriptor desc;
            u64 token = 0;
            u32 consecutive_failures = 0;
            bool enabled = true;
            bool alive = true;
            Fn fn;
        };

        std::vector<std::unique_ptr<Entry>> entries;
        usize dispatch_depth = 0;
        bool dirty = false;
        bool needs_compaction = false;

        [[nodiscard]] std::type_index type() const noexcept override { return std::type_index(typeid(Ctx)); }

        void compact() {
            std::erase_if(entries, [](const std::unique_ptr<Entry>& slot) { return slot == nullptr || !slot->alive; });
            needs_compaction = false;
        }

        void upsert(HookDescriptor desc, u64 token, Fn fn) {
            const auto existing = std::find_if(entries.begin(), entries.end(), [&](const std::unique_ptr<Entry>& slot) {
                return slot != nullptr && slot->alive && slot->desc.mod_id == desc.mod_id && slot->desc.id == desc.id;
            });
            if (existing != entries.end()) {
                (*existing)->alive = false;
                if (dispatch_depth == 0) {
                    compact();
                } else {
                    needs_compaction = true;
                }
            }
            auto entry = std::make_unique<Entry>();
            entry->desc = std::move(desc);
            entry->token = token;
            entry->fn = std::move(fn);
            entries.push_back(std::move(entry));
            dirty = true;
        }

        [[nodiscard]] Entry* find_unique_by_id(StrView handler_id) {
            Entry* found = nullptr;
            for (auto& slot : entries) {
                Entry* const entry = slot.get();
                if (entry == nullptr || !entry->alive || entry->desc.id != handler_id) continue;
                if (found != nullptr) return nullptr;
                found = entry;
            }
            return found;
        }

        [[nodiscard]] Entry* find_identity(StrView mod_id, StrView handler_id) {
            for (auto& slot : entries) {
                Entry* const entry = slot.get();
                if (entry == nullptr || !entry->alive) continue;
                if (entry->desc.mod_id == mod_id && entry->desc.id == handler_id) return entry;
            }
            return nullptr;
        }

        void deactivate(Entry& entry) {
            entry.alive = false;
            if (dispatch_depth == 0) {
                compact();
            } else {
                needs_compaction = true;
            }
        }

        bool remove_handler(StrView handler_id) override {
            Entry* const entry = find_unique_by_id(handler_id);
            if (entry == nullptr) return false;
            deactivate(*entry);
            return true;
        }

        bool remove_handler(StrView mod_id, StrView handler_id) override {
            Entry* const entry = find_identity(mod_id, handler_id);
            if (entry == nullptr) return false;
            deactivate(*entry);
            return true;
        }

        bool remove_token(u64 token) override {
            const auto it = std::find_if(entries.begin(), entries.end(), [&](const std::unique_ptr<Entry>& slot) {
                return slot != nullptr && slot->alive && slot->token == token;
            });
            if (it == entries.end()) return false;
            deactivate(**it);
            return true;
        }

        usize remove_mod(StrView mod_id) override {
            usize removed = 0;
            for (auto& slot : entries) {
                Entry* const entry = slot.get();
                if (entry == nullptr || !entry->alive || entry->desc.mod_id != mod_id) continue;
                entry->alive = false;
                ++removed;
            }
            if (removed != 0) {
                if (dispatch_depth == 0) {
                    compact();
                } else {
                    needs_compaction = true;
                }
            }
            return removed;
        }

        bool set_enabled(StrView handler_id, bool enabled) override {
            Entry* const entry = find_unique_by_id(handler_id);
            if (entry == nullptr) return false;
            entry->enabled = enabled;
            if (enabled) entry->consecutive_failures = 0;
            return true;
        }

        bool set_enabled(StrView mod_id, StrView handler_id, bool enabled) override {
            Entry* const entry = find_identity(mod_id, handler_id);
            if (entry == nullptr) return false;
            entry->enabled = enabled;
            if (enabled) entry->consecutive_failures = 0;
            return true;
        }

        void clear_entries() override {
            if (dispatch_depth == 0) {
                entries.clear();
                needs_compaction = false;
                dirty = false;
                return;
            }
            for (auto& slot : entries) {
                if (slot != nullptr) slot->alive = false;
            }
            needs_compaction = true;
        }

        [[nodiscard]] usize size() const noexcept override {
            usize count = 0;
            for (const auto& slot : entries) {
                if (slot != nullptr && slot->alive) ++count;
            }
            return count;
        }

        void ensure_sorted() {
            if (!dirty) return;
            std::sort(entries.begin(), entries.end(),
                      [](const std::unique_ptr<Entry>& a, const std::unique_ptr<Entry>& b) {
                          const HookDescriptor& da = a->desc;
                          const HookDescriptor& db = b->desc;
                          if (da.phase != db.phase) {
                              return static_cast<u8>(da.phase) < static_cast<u8>(db.phase);
                          }
                          if (da.priority != db.priority) {
                              return da.priority < db.priority;
                          }
                          if (da.mod_id != db.mod_id) {
                              return da.mod_id < db.mod_id;
                          }
                          if (da.id != db.id) {
                              return da.id < db.id;
                          }
                          return a->token < b->token;
                      });
            dirty = false;
        }

        DispatchReport dispatch(StrView hook_name, Ctx& ctx, u32 fault_limit, const ErrorSink& error_sink) {
            if (dispatch_depth == 0) {
                if (needs_compaction) compact();
                ensure_sorted();
            }

            struct DispatchGuard {
                TypedChannel& channel;
                ~DispatchGuard() {
                    if (--channel.dispatch_depth == 0 && channel.needs_compaction) {
                        channel.compact();
                    }
                }
            };
            ++dispatch_depth;
            DispatchGuard guard{*this};

            DispatchReport report{};
            const usize snapshot = entries.size();
            for (usize i = 0; i < snapshot; ++i) {
                if (report.aborted) break;
                Entry* const entry = entries[i].get();
                if (entry == nullptr || !entry->alive || !entry->enabled) continue;
                if (report.cancelled && entry->desc.phase != HookPhase::After) continue;

                ++report.executed_count;
                bool succeeded = false;
                HookControl control = HookControl::Continue;
                Str error;
                try {
                    auto res = entry->fn(ctx);
                    if (res) {
                        succeeded = true;
                        control = *res;
                    } else {
                        error = std::move(res.error());
                    }
                } catch (const std::exception& ex) {
                    error = ex.what();
                } catch (...) {
                    error = "unknown non-standard exception";
                }

                if (!succeeded) {
                    record_failure(hook_name, *entry, error, fault_limit, error_sink, report);
                    continue;
                }
                entry->consecutive_failures = 0;
                if (control == HookControl::Cancel) {
                    report.cancelled = true;
                } else if (control == HookControl::AbortAll) {
                    report.cancelled = true;
                    report.aborted = true;
                    break;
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

    bool unregister_token(StrView hook_name, u64 token);
    void purge_channels();

    ankerl::unordered_dense::map<Str, std::unique_ptr<IChannel>, TransparentStrHash, TransparentStrEqual> channels_;
    ErrorSink error_sink_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    u64 next_token_ = 0;
    u32 fault_limit_ = 0;
    usize dispatch_depth_ = 0;
    bool pending_clear_ = false;

    friend class HookGuard;
};

} // namespace openbof3::sdk::modding
