#include <openbof/modding/subsystem_registry.hpp>

#include <algorithm>
#include <array>
#include <utility>

namespace openbof {

namespace {

inline constexpr std::array<StrView, 9> kFixedSlots = {
    subsystem_slots::kUIBackend,      subsystem_slots::kUIHud,
    subsystem_slots::kUIMenu,         subsystem_slots::kBattleRules,
    subsystem_slots::kRenderPostFX,   subsystem_slots::kAudioMixer,
    subsystem_slots::kClientFeedback, subsystem_slots::kClientNotifications,
    subsystem_slots::kGameMode,
};

[[nodiscard]] bool has_exact_digits(StrView text, usize expected_digits) noexcept {
    if (text.size() != expected_digits) return false;
    return std::ranges::all_of(text, [](char ch) { return ch >= '0' && ch <= '9'; });
}

[[nodiscard]] Expected<Str, SubsystemError> format_prefixed_slot(StrView prefix, u32 index, usize digits) {
    u32 limit = 1u;
    for (usize i = 0; i < digits; ++i) limit *= 10u;
    if (index >= limit) return std::unexpected(SubsystemError::InvalidSlot);

    Str result;
    result.reserve(prefix.size() + digits);
    result.append(prefix);
    const usize start = result.size();
    result.resize(start + digits, '0');
    u32 value = index;
    for (usize i = digits; i > 0u; --i) {
        result[start + i - 1u] = static_cast<char>('0' + (value % 10u));
        value /= 10u;
    }
    return result;
}

} // namespace

StrView subsystem_error_name(SubsystemError error) noexcept {
    switch (error) {
    case SubsystemError::InvalidSlot:
        return "invalid slot";
    case SubsystemError::EmptyImplID:
        return "empty implementation id";
    case SubsystemError::DuplicateImpl:
        return "duplicate implementation";
    case SubsystemError::NotFound:
        return "not found";
    case SubsystemError::TypeMismatch:
        return "type mismatch";
    case SubsystemError::Unavailable:
        return "unavailable";
    }
    return "unknown";
}

bool is_valid_subsystem_slot(StrView slot) noexcept {
    for (const StrView fixed : kFixedSlots) {
        if (slot == fixed) return true;
    }
    if (slot.starts_with(subsystem_slots::kAreaPrefix)) {
        return has_exact_digits(slot.substr(subsystem_slots::kAreaPrefix.size()), subsystem_slots::kAreaDigits);
    }
    if (slot.starts_with(subsystem_slots::kChapterPrefix)) {
        return has_exact_digits(slot.substr(subsystem_slots::kChapterPrefix.size()), subsystem_slots::kChapterDigits);
    }
    if (slot.starts_with(subsystem_slots::kBossPrefix)) {
        return has_exact_digits(slot.substr(subsystem_slots::kBossPrefix.size()), subsystem_slots::kBossDigits);
    }
    if (slot.starts_with(subsystem_slots::kMagicPrefix)) {
        return has_exact_digits(slot.substr(subsystem_slots::kMagicPrefix.size()), subsystem_slots::kMagicDigits);
    }
    return false;
}

Expected<Str, SubsystemError> format_area_slot(u32 index) {
    return format_prefixed_slot(subsystem_slots::kAreaPrefix, index, subsystem_slots::kAreaDigits);
}

Expected<Str, SubsystemError> format_chapter_slot(u32 index) {
    return format_prefixed_slot(subsystem_slots::kChapterPrefix, index, subsystem_slots::kChapterDigits);
}

Expected<Str, SubsystemError> format_boss_slot(u32 index) {
    return format_prefixed_slot(subsystem_slots::kBossPrefix, index, subsystem_slots::kBossDigits);
}

Expected<Str, SubsystemError> format_magic_slot(u32 index) {
    return format_prefixed_slot(subsystem_slots::kMagicPrefix, index, subsystem_slots::kMagicDigits);
}

SubsystemRegistry::SlotEntry* SubsystemRegistry::find_slot(StrView slot) noexcept {
    const auto it = std::ranges::lower_bound(slots_, slot, {}, &SlotEntry::slot);
    if (it == slots_.end() || it->slot != slot) return nullptr;
    return &(*it);
}

const SubsystemRegistry::SlotEntry* SubsystemRegistry::find_slot(StrView slot) const noexcept {
    const auto it = std::ranges::lower_bound(slots_, slot, {}, &SlotEntry::slot);
    if (it == slots_.end() || it->slot != slot) return nullptr;
    return &(*it);
}

Expected<void, SubsystemError> SubsystemRegistry::register_impl(StrView slot, StrView impl_id,
                                                                std::shared_ptr<ISubsystem> impl, i32 priority) {
    if (!is_valid_subsystem_slot(slot)) return std::unexpected(SubsystemError::InvalidSlot);
    if (impl_id.empty()) return std::unexpected(SubsystemError::EmptyImplID);
    if (!impl) return std::unexpected(SubsystemError::Unavailable);

    auto slot_it = std::ranges::lower_bound(slots_, slot, {}, &SlotEntry::slot);
    if (slot_it == slots_.end() || slot_it->slot != slot) {
        slot_it = slots_.insert(slot_it, SlotEntry{Str(slot), {}, {}});
    }

    for (const auto& entry : slot_it->impls) {
        if (entry.impl_id == impl_id) return std::unexpected(SubsystemError::DuplicateImpl);
    }

    ImplEntry entry{
        Str(impl_id),
        std::move(impl),
        priority,
        next_order_++,
    };
    const auto before = [](const ImplEntry& a, const ImplEntry& b) {
        if (a.priority != b.priority) return a.priority > b.priority;
        return a.registration_order < b.registration_order;
    };
    const auto insert_at = std::ranges::lower_bound(slot_it->impls, entry, before);
    slot_it->impls.insert(insert_at, std::move(entry));
    return {};
}

bool SubsystemRegistry::unregister_impl(StrView slot, StrView impl_id) {
    auto* entry = find_slot(slot);
    if (!entry) return false;
    const usize erased = std::erase_if(entry->impls, [impl_id](const ImplEntry& e) { return e.impl_id == impl_id; });
    if (erased == 0u) return false;
    if (entry->selected_impl_id == impl_id) entry->selected_impl_id.clear();
    if (entry->impls.empty()) {
        const auto slot_it = std::ranges::lower_bound(slots_, slot, {}, &SlotEntry::slot);
        if (slot_it != slots_.end() && slot_it->slot == slot) slots_.erase(slot_it);
    }
    return true;
}

Expected<void, SubsystemError> SubsystemRegistry::select(StrView slot, StrView impl_id) {
    if (!is_valid_subsystem_slot(slot)) return std::unexpected(SubsystemError::InvalidSlot);
    if (impl_id.empty()) return std::unexpected(SubsystemError::EmptyImplID);
    auto* entry = find_slot(slot);
    if (!entry) return std::unexpected(SubsystemError::NotFound);

    const auto it = std::ranges::find_if(entry->impls, [impl_id](const ImplEntry& e) { return e.impl_id == impl_id; });
    if (it == entry->impls.end()) return std::unexpected(SubsystemError::NotFound);
    if (!it->impl || !it->impl->available()) return std::unexpected(SubsystemError::Unavailable);
    entry->selected_impl_id.assign(impl_id);
    return {};
}

void SubsystemRegistry::clear_selection(StrView slot) {
    if (auto* entry = find_slot(slot)) entry->selected_impl_id.clear();
}

std::shared_ptr<ISubsystem> SubsystemRegistry::resolve(StrView slot) const {
    const auto* entry = find_slot(slot);
    if (!entry) return nullptr;

    if (!entry->selected_impl_id.empty()) {
        const auto selected = std::ranges::find_if(
            entry->impls, [&](const ImplEntry& e) { return e.impl_id == entry->selected_impl_id; });
        if (selected != entry->impls.end() && selected->impl && selected->impl->available()) {
            return selected->impl;
        }
    }

    for (const auto& candidate : entry->impls) {
        if (candidate.impl && candidate.impl->available()) return candidate.impl;
    }
    return nullptr;
}

std::vector<SubsystemInfo> SubsystemRegistry::list(StrView slot) const {
    const auto* entry = find_slot(slot);
    if (!entry) return {};
    std::vector<SubsystemInfo> out;
    out.reserve(entry->impls.size());
    for (const auto& e : entry->impls) {
        out.push_back(SubsystemInfo{
            entry->slot,
            e.impl_id,
            e.priority,
            e.registration_order,
            e.impl ? e.impl->type_tag() : StrID{},
            e.impl ? e.impl->available() : false,
        });
    }
    return out;
}

std::vector<Str> SubsystemRegistry::list_slots() const {
    std::vector<Str> out;
    out.reserve(slots_.size());
    for (const auto& entry : slots_) out.push_back(entry.slot);
    return out;
}

} // namespace openbof
