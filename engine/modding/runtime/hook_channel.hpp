#pragma once

#include <engine/core/raii/scope_exit.hpp>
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

    [[nodiscard]] virtual std::type_index Type() const noexcept = 0;

    void Compact();
    void UpsertEntry(std::unique_ptr<HookEntryBase> entry, HookDescriptor desc, u64 token);
    [[nodiscard]] HookEntryBase* FindUniqueById(StrView handler_id);
    [[nodiscard]] HookEntryBase* FindIdentity(StrView mod_id, StrView handler_id);
    void Deactivate(HookEntryBase& entry);
    bool RemoveHandler(StrView handler_id);
    bool RemoveHandler(StrView mod_id, StrView handler_id);
    bool RemoveToken(u64 token);
    usize RemoveMod(StrView mod_id);
    bool SetEnabled(StrView handler_id, bool enabled);
    bool SetEnabled(StrView mod_id, StrView handler_id, bool enabled);
    void ClearEntries();
    [[nodiscard]] usize size() const noexcept;
    void EnsureSorted();
    void PrepareDispatch();

    static bool ShouldSkip(const HookEntryBase* entry, const DispatchReport& report) noexcept;
    static void ApplyControl(HookControl control, DispatchReport& report) noexcept;
    static void RecordFailure(StrView hook_name, HookEntryBase& entry, StrView msg, u32 fault_limit,
                              const HookErrorSink& error_sink, DispatchReport& report);

    auto EnterDispatch() noexcept {
        ++dispatch_depth;
        return core::raii::MakeScopeExit([this] {
            if (--dispatch_depth == 0 && needs_compaction) {
                Compact();
            }
        });
    }
};

template <class Ctx> struct TypedHookChannel final : HookChannelBase {
    using Fn = std::function<Expected<HookControl, Str>(Ctx&)>;

    struct TypedEntry final : HookEntryBase {
        Fn fn;
    };

    [[nodiscard]] std::type_index Type() const noexcept override { return std::type_index(typeid(Ctx)); }

    void Upsert(HookDescriptor desc, u64 token, Fn fn) {
        auto entry = std::make_unique<TypedEntry>();
        entry->fn = std::move(fn);
        UpsertEntry(std::move(entry), std::move(desc), token);
    }

    static bool InvokeEntry(TypedEntry& entry, Ctx& ctx, HookControl& control, Str& error) {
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

    DispatchReport Dispatch(StrView hook_name, Ctx& ctx, u32 fault_limit, const HookErrorSink& error_sink) {
        PrepareDispatch();
        auto guard = EnterDispatch();

        DispatchReport report{};
        const usize snapshot = entries.size();
        for (usize i = 0; i < snapshot && !report.aborted; ++i) {
            auto* const entry = static_cast<TypedEntry*>(entries[i].get());
            if (ShouldSkip(entry, report)) continue;

            ++report.executed_count;
            HookControl control = HookControl::Continue;
            Str error;
            if (!InvokeEntry(*entry, ctx, control, error)) {
                RecordFailure(hook_name, *entry, error, fault_limit, error_sink, report);
                continue;
            }
            entry->consecutive_failures = 0;
            ApplyControl(control, report);
        }
        return report;
    }
};

} // namespace openbof::modding::detail
