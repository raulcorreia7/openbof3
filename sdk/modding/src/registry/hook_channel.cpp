#include <openbof/modding/hook_channel.hpp>

#include <algorithm>
#include <utility>

namespace openbof::modding::detail {

HookChannelBase::DispatchGuard::DispatchGuard(HookChannelBase& ch) noexcept : channel(ch) {
    ++channel.dispatch_depth;
}

HookChannelBase::DispatchGuard::~DispatchGuard() {
    if (--channel.dispatch_depth == 0 && channel.needs_compaction) {
        channel.compact();
    }
}

void HookChannelBase::compact() {
    std::erase_if(entries, [](const std::unique_ptr<HookEntryBase>& slot) { return slot == nullptr || !slot->alive; });
    needs_compaction = false;
}

void HookChannelBase::upsert_entry(std::unique_ptr<HookEntryBase> entry, HookDescriptor desc, u64 token) {
    const auto existing = std::ranges::find_if(entries, [&](const std::unique_ptr<HookEntryBase>& slot) {
        return slot != nullptr && slot->alive && slot->desc.mod_id == desc.mod_id && slot->desc.id == desc.id;
    });
    if (existing != entries.end()) {
        deactivate(**existing);
    }
    entry->desc = std::move(desc);
    entry->token = token;
    entries.push_back(std::move(entry));
    dirty = true;
}

HookEntryBase* HookChannelBase::find_unique_by_id(StrView handler_id) {
    HookEntryBase* found = nullptr;
    for (auto& slot : entries) {
        HookEntryBase* const entry = slot.get();
        if (entry == nullptr || !entry->alive || entry->desc.id != handler_id) continue;
        if (found != nullptr) return nullptr;
        found = entry;
    }
    return found;
}

HookEntryBase* HookChannelBase::find_identity(StrView mod_id, StrView handler_id) {
    for (auto& slot : entries) {
        HookEntryBase* const entry = slot.get();
        if (entry == nullptr || !entry->alive) continue;
        if (entry->desc.mod_id == mod_id && entry->desc.id == handler_id) return entry;
    }
    return nullptr;
}

void HookChannelBase::deactivate(HookEntryBase& entry) {
    entry.alive = false;
    if (dispatch_depth == 0) {
        compact();
    } else {
        needs_compaction = true;
    }
}

bool HookChannelBase::remove_handler(StrView handler_id) {
    HookEntryBase* const entry = find_unique_by_id(handler_id);
    if (entry == nullptr) return false;
    deactivate(*entry);
    return true;
}

bool HookChannelBase::remove_handler(StrView mod_id, StrView handler_id) {
    HookEntryBase* const entry = find_identity(mod_id, handler_id);
    if (entry == nullptr) return false;
    deactivate(*entry);
    return true;
}

bool HookChannelBase::remove_token(u64 token) {
    const auto it = std::ranges::find_if(entries, [&](const std::unique_ptr<HookEntryBase>& slot) {
        return slot != nullptr && slot->alive && slot->token == token;
    });
    if (it == entries.end()) return false;
    deactivate(**it);
    return true;
}

usize HookChannelBase::remove_mod(StrView mod_id) {
    usize removed = 0;
    for (auto& slot : entries) {
        HookEntryBase* const entry = slot.get();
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

bool HookChannelBase::set_enabled(StrView handler_id, bool enabled) {
    HookEntryBase* const entry = find_unique_by_id(handler_id);
    if (entry == nullptr) return false;
    entry->enabled = enabled;
    if (enabled) entry->consecutive_failures = 0;
    return true;
}

bool HookChannelBase::set_enabled(StrView mod_id, StrView handler_id, bool enabled) {
    HookEntryBase* const entry = find_identity(mod_id, handler_id);
    if (entry == nullptr) return false;
    entry->enabled = enabled;
    if (enabled) entry->consecutive_failures = 0;
    return true;
}

void HookChannelBase::clear_entries() {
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

usize HookChannelBase::size() const noexcept {
    usize count = 0;
    for (const auto& slot : entries) {
        if (slot != nullptr && slot->alive) ++count;
    }
    return count;
}

void HookChannelBase::ensure_sorted() {
    if (!dirty) return;
    std::ranges::sort(entries, [](const std::unique_ptr<HookEntryBase>& a, const std::unique_ptr<HookEntryBase>& b) {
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

void HookChannelBase::prepare_dispatch() {
    if (dispatch_depth == 0) {
        if (needs_compaction) compact();
        ensure_sorted();
    }
}

bool HookChannelBase::should_skip(const HookEntryBase* entry, const DispatchReport& report) noexcept {
    if (entry == nullptr || !entry->alive || !entry->enabled) return true;
    return report.cancelled && entry->desc.phase != HookPhase::After;
}

void HookChannelBase::apply_control(HookControl control, DispatchReport& report) noexcept {
    if (control == HookControl::Cancel) {
        report.cancelled = true;
    } else if (control == HookControl::AbortAll) {
        report.cancelled = true;
        report.aborted = true;
    }
}

void HookChannelBase::record_failure(StrView hook_name, HookEntryBase& entry, StrView msg, u32 fault_limit,
                                     const HookErrorSink& error_sink, DispatchReport& report) {
    ++entry.consecutive_failures;
    if (fault_limit > 0 && entry.consecutive_failures >= fault_limit) {
        entry.enabled = false;
    }
    HookFailure fail{Str(hook_name), entry.desc.id, entry.desc.mod_id, Str(msg)};
    if (error_sink) error_sink(fail);
    report.failures.push_back(std::move(fail));
}

} // namespace openbof::modding::detail
