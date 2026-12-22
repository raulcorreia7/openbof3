#pragma once

#include <openbof/modding/hook_types.hpp>

#include <exception>
#include <functional>
#include <memory>
#include <typeindex>
#include <utility>
#include <vector>

namespace openbof::modding::detail {

struct HookEntryBase {
    HookDescriptor desc;
    u64 token = 0;
    u32 consecutive_failures = 0;
    bool enabled = true;
    bool alive = true;

    HookEntryBase() = default;
    virtual ~HookEntryBase() = default;
    HookEntryBase(const HookEntryBase&) = delete;
    HookEntryBase& operator=(const HookEntryBase&) = delete;
};

struct HookChannelBase {
    std::vector<std::unique_ptr<HookEntryBase>> entries;
    usize dispatch_depth = 0;
    bool dirty = false;
    bool needs_compaction = false;

    HookChannelBase() = default;
    virtual ~HookChannelBase() = default;
    HookChannelBase(const HookChannelBase&) = delete;
    HookChannelBase& operator=(const HookChannelBase&) = delete;

    [[nodiscard]] virtual std::type_index type() const noexcept = 0;

    void compact();
    void upsert_entry(std::unique_ptr<HookEntryBase> entry, HookDescriptor desc, u64 token);
    [[nodiscard]] HookEntryBase* find_unique_by_id(StrView handler_id);
    [[nodiscard]] HookEntryBase* find_identity(StrView mod_id, StrView handler_id);
    void deactivate(HookEntryBase& entry);
    bool remove_handler(StrView handler_id);
    bool remove_handler(StrView mod_id, StrView handler_id);
    bool remove_token(u64 token);
    usize remove_mod(StrView mod_id);
    bool set_enabled(StrView handler_id, bool enabled);
    bool set_enabled(StrView mod_id, StrView handler_id, bool enabled);
    void clear_entries();
    [[nodiscard]] usize size() const noexcept;
    void ensure_sorted();
    void prepare_dispatch();

    static bool should_skip(const HookEntryBase* entry, const DispatchReport& report) noexcept;
    static void apply_control(HookControl control, DispatchReport& report) noexcept;
    static void record_failure(StrView hook_name, HookEntryBase& entry, StrView msg, u32 fault_limit,
                               const HookErrorSink& error_sink, DispatchReport& report);

    struct DispatchGuard {
        HookChannelBase& channel;
        explicit DispatchGuard(HookChannelBase& ch) noexcept;
        ~DispatchGuard();
    };
};

template <class Ctx> struct TypedHookChannel final : HookChannelBase {
    using Fn = std::function<Expected<HookControl, Str>(Ctx&)>;

    struct TypedEntry final : HookEntryBase {
        Fn fn;
    };

    [[nodiscard]] std::type_index type() const noexcept override { return std::type_index(typeid(Ctx)); }

    void upsert(HookDescriptor desc, u64 token, Fn fn) {
        auto entry = std::make_unique<TypedEntry>();
        entry->fn = std::move(fn);
        upsert_entry(std::move(entry), std::move(desc), token);
    }

    static bool invoke_entry(TypedEntry& entry, Ctx& ctx, HookControl& control, Str& error) {
        try {
            auto res = entry.fn(ctx);
            if (res) {
                control = *res;
                return true;
            }
            error = std::move(res.error());
        } catch (const std::exception& ex) {
            error = ex.what();
        } catch (...) {
            error = "unknown non-standard exception";
        }
        return false;
    }

    DispatchReport dispatch(StrView hook_name, Ctx& ctx, u32 fault_limit, const HookErrorSink& error_sink) {
        prepare_dispatch();
        DispatchGuard guard{*this};

        DispatchReport report{};
        const usize snapshot = entries.size();
        for (usize i = 0; i < snapshot && !report.aborted; ++i) {
            auto* const entry = static_cast<TypedEntry*>(entries[i].get());
            if (should_skip(entry, report)) continue;

            ++report.executed_count;
            HookControl control = HookControl::Continue;
            Str error;
            if (!invoke_entry(*entry, ctx, control, error)) {
                record_failure(hook_name, *entry, error, fault_limit, error_sink, report);
                continue;
            }
            entry->consecutive_failures = 0;
            apply_control(control, report);
        }
        return report;
    }
};

} // namespace openbof::modding::detail
