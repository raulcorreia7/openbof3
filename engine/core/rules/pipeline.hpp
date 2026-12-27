#pragma once

// Priority-ordered RulePipeline supporting Before (cancellation), Override (replacement),
// Modify (mutation), and After (post-commit broadcast) hook phases with source-ID removal.

#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <algorithm>
#include <functional>
#include <utility>
#include <vector>

namespace core::rules {

enum class HookPhase : u8 {
    Before,
    Override,
    Modify,
    After,
};

enum class PipelineOutcome : u8 {
    Completed,
    Cancelled,
    Overridden,
};

template <class Context> class RulePipeline {
public:
    using HookFn = std::function<bool(Context&)>;

    RulePipeline() = default;

    void AddHook(StrID source_id, HookPhase phase, i32 priority, HookFn fn) {
        if (!fn) return;
        const u64 seq = m_next_sequence++;
        m_hooks.push_back(HookEntry{source_id, phase, priority, seq, std::move(fn)});
        std::ranges::stable_sort(m_hooks, [](const HookEntry& a, const HookEntry& b) noexcept {
            if (a.phase != b.phase) return static_cast<u8>(a.phase) < static_cast<u8>(b.phase);
            if (a.priority != b.priority) return a.priority < b.priority;
            return a.sequence < b.sequence;
        });
    }

    usize RemoveBySource(StrID source_id) noexcept {
        return std::erase_if(m_hooks, [source_id](const HookEntry& e) noexcept { return e.source_id == source_id; });
    }

    void Clear() noexcept { m_hooks.clear(); }

    [[nodiscard]] usize HookCount() const noexcept { return m_hooks.size(); }

    // Runs Before -> (Override | default_action) -> Modify -> After.
    // A Before hook returning false cancels execution immediately.
    // The first Override hook returning true replaces default_action.
    template <class DefaultFn> PipelineOutcome Execute(Context& ctx, DefaultFn&& default_action) const {
        for (const HookEntry& entry : m_hooks) {
            if (entry.phase == HookPhase::Before && !entry.fn(ctx)) {
                return PipelineOutcome::Cancelled;
            }
        }

        bool overridden = false;
        for (const HookEntry& entry : m_hooks) {
            if (entry.phase == HookPhase::Override && entry.fn(ctx)) {
                overridden = true;
                break;
            }
        }
        if (!overridden) {
            std::forward<DefaultFn>(default_action)(ctx);
        }

        for (const HookEntry& entry : m_hooks) {
            if (entry.phase == HookPhase::Modify) {
                (void)entry.fn(ctx);
            }
        }
        for (const HookEntry& entry : m_hooks) {
            if (entry.phase == HookPhase::After) {
                (void)entry.fn(ctx);
            }
        }
        return overridden ? PipelineOutcome::Overridden : PipelineOutcome::Completed;
    }

private:
    struct HookEntry {
        StrID source_id{};
        HookPhase phase = HookPhase::Modify;
        i32 priority = 0;
        u64 sequence = 0u;
        HookFn fn{};
    };

    std::vector<HookEntry> m_hooks{};
    u64 m_next_sequence = 0u;
};

} // namespace core::rules
