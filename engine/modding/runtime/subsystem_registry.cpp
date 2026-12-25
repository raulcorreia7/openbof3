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

[[nodiscard]] bool HasExactDigits(StrView text, usize expected_digits) noexcept {
    if (text.size() != expected_digits) return false;
    return std::ranges::all_of(text, [](char ch) { return ch >= '0' && ch <= '9'; });
}

inline constexpr u32 kDecimalRadix = 10u;

[[nodiscard]] Expected<Str, SubsystemError> FormatPrefixedSlot(StrView prefix, u32 index, usize digits) {
    u32 limit = 1u;
    for (usize i = 0; i < digits; ++i) limit *= kDecimalRadix;
    if (index >= limit) return std::unexpected(SubsystemError::InvalidSlot);

    Str result;
    result.reserve(prefix.size() + digits);
    result.append(prefix);
    const usize start = result.size();
    result.resize(start + digits, '0');
    u32 value = index;
    for (usize i = digits; i > 0u; --i) {
        result[start + i - 1u] = static_cast<char>('0' + (value % kDecimalRadix));
        value /= kDecimalRadix;
    }
    return result;
}

bool IsBuiltinParameterizedPrefix(StrView slot) noexcept {
    return slot.starts_with(subsystem_slots::kAreaPrefix) || slot.starts_with(subsystem_slots::kChapterPrefix) ||
           slot.starts_with(subsystem_slots::kBossPrefix) || slot.starts_with(subsystem_slots::kMagicPrefix);
}

bool IsValidSegmentChar(char ch) noexcept {
    return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_' || ch == '-';
}

} // namespace

StrView SubsystemErrorName(SubsystemError error) noexcept {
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

bool IsValidBuiltinSubsystemSlot(StrView slot) noexcept {
    for (const StrView fixed : kFixedSlots) {
        if (slot == fixed) return true;
    }
    if (slot.starts_with(subsystem_slots::kAreaPrefix)) {
        return HasExactDigits(slot.substr(subsystem_slots::kAreaPrefix.size()), subsystem_slots::kAreaDigits);
    }
    if (slot.starts_with(subsystem_slots::kChapterPrefix)) {
        return HasExactDigits(slot.substr(subsystem_slots::kChapterPrefix.size()), subsystem_slots::kChapterDigits);
    }
    if (slot.starts_with(subsystem_slots::kBossPrefix)) {
        return HasExactDigits(slot.substr(subsystem_slots::kBossPrefix.size()), subsystem_slots::kBossDigits);
    }
    if (slot.starts_with(subsystem_slots::kMagicPrefix)) {
        return HasExactDigits(slot.substr(subsystem_slots::kMagicPrefix.size()), subsystem_slots::kMagicDigits);
    }
    return false;
}

bool IsValidCustomSubsystemSlot(StrView slot) noexcept {
    if (slot.empty() || IsBuiltinParameterizedPrefix(slot)) return false;
    if (IsValidBuiltinSubsystemSlot(slot)) return false;
    usize dot_count = 0u;
    usize segment_len = 0u;
    for (const char ch : slot) {
        if (ch == '.') {
            if (segment_len == 0u) return false;
            ++dot_count;
            segment_len = 0u;
            continue;
        }
        if (!IsValidSegmentChar(ch)) return false;
        if (segment_len == 0u && (ch < 'a' || ch > 'z')) return false;
        ++segment_len;
    }
    return dot_count >= 1u && segment_len > 0u;
}

bool IsValidSubsystemSlot(StrView slot) noexcept {
    return IsValidBuiltinSubsystemSlot(slot) || IsValidCustomSubsystemSlot(slot);
}

Expected<Str, SubsystemError> FormatAreaSlot(u32 index) {
    return FormatPrefixedSlot(subsystem_slots::kAreaPrefix, index, subsystem_slots::kAreaDigits);
}

Expected<Str, SubsystemError> FormatChapterSlot(u32 index) {
    return FormatPrefixedSlot(subsystem_slots::kChapterPrefix, index, subsystem_slots::kChapterDigits);
}

Expected<Str, SubsystemError> FormatBossSlot(u32 index) {
    return FormatPrefixedSlot(subsystem_slots::kBossPrefix, index, subsystem_slots::kBossDigits);
}

Expected<Str, SubsystemError> FormatMagicSlot(u32 index) {
    return FormatPrefixedSlot(subsystem_slots::kMagicPrefix, index, subsystem_slots::kMagicDigits);
}

SubsystemRegistry::SlotEntry* SubsystemRegistry::FindSlot(StrView slot) noexcept {
    const auto it = std::ranges::lower_bound(m_slots, slot, {}, &SlotEntry::slot);
    if (it == m_slots.end() || it->slot != slot) return nullptr;
    return &(*it);
}

const SubsystemRegistry::SlotEntry* SubsystemRegistry::FindSlot(StrView slot) const noexcept {
    const auto it = std::ranges::lower_bound(m_slots, slot, {}, &SlotEntry::slot);
    if (it == m_slots.end() || it->slot != slot) return nullptr;
    return &(*it);
}

Expected<void, SubsystemError> SubsystemRegistry::RegisterImpl(StrView slot, StrView impl_id,
                                                               std::shared_ptr<ISubsystem> impl, i32 priority) {
    if (!IsValidSubsystemSlot(slot)) return std::unexpected(SubsystemError::InvalidSlot);
    if (impl_id.empty()) return std::unexpected(SubsystemError::EmptyImplID);
    if (!impl) return std::unexpected(SubsystemError::Unavailable);

    auto slot_it = std::ranges::lower_bound(m_slots, slot, {}, &SlotEntry::slot);
    if (slot_it == m_slots.end() || slot_it->slot != slot) {
        slot_it = m_slots.insert(slot_it, SlotEntry{Str(slot), {}, {}});
    }

    for (const auto& entry : slot_it->impls) {
        if (entry.impl_id == impl_id) return std::unexpected(SubsystemError::DuplicateImpl);
    }

    ImplEntry entry{
        Str(impl_id),
        std::move(impl),
        priority,
        m_next_order++,
    };
    const auto before = [](const ImplEntry& a, const ImplEntry& b) {
        if (a.priority != b.priority) return a.priority > b.priority;
        return a.registration_order < b.registration_order;
    };
    const auto insert_at = std::ranges::lower_bound(slot_it->impls, entry, before);
    slot_it->impls.insert(insert_at, std::move(entry));
    return {};
}

bool SubsystemRegistry::UnregisterImpl(StrView slot, StrView impl_id) {
    auto* entry = FindSlot(slot);
    if (!entry) return false;
    const usize erased = std::erase_if(entry->impls, [impl_id](const ImplEntry& e) { return e.impl_id == impl_id; });
    if (erased == 0u) return false;
    if (entry->selected_impl_id == impl_id) entry->selected_impl_id.clear();
    if (entry->impls.empty()) {
        const auto slot_it = std::ranges::lower_bound(m_slots, slot, {}, &SlotEntry::slot);
        if (slot_it != m_slots.end() && slot_it->slot == slot) m_slots.erase(slot_it);
    }
    return true;
}

Expected<void, SubsystemError> SubsystemRegistry::Select(StrView slot, StrView impl_id) {
    if (!IsValidSubsystemSlot(slot)) return std::unexpected(SubsystemError::InvalidSlot);
    if (impl_id.empty()) return std::unexpected(SubsystemError::EmptyImplID);
    auto* entry = FindSlot(slot);
    if (!entry) return std::unexpected(SubsystemError::NotFound);

    const auto it = std::ranges::find_if(entry->impls, [impl_id](const ImplEntry& e) { return e.impl_id == impl_id; });
    if (it == entry->impls.end()) return std::unexpected(SubsystemError::NotFound);
    if (!it->impl || !it->impl->Available()) return std::unexpected(SubsystemError::Unavailable);
    entry->selected_impl_id.assign(impl_id);
    return {};
}

void SubsystemRegistry::ClearSelection(StrView slot) {
    if (auto* entry = FindSlot(slot)) entry->selected_impl_id.clear();
}

std::vector<std::shared_ptr<ISubsystem>> SubsystemRegistry::ResolveChain(StrView slot) const {
    const auto* entry = FindSlot(slot);
    if (!entry) return {};

    std::vector<std::shared_ptr<ISubsystem>> chain;
    chain.reserve(entry->impls.size());

    if (!entry->selected_impl_id.empty()) {
        const auto selected = std::ranges::find_if(
            entry->impls, [&](const ImplEntry& e) { return e.impl_id == entry->selected_impl_id; });
        if (selected != entry->impls.end() && selected->impl && selected->impl->Available()) {
            chain.push_back(selected->impl);
        }
    }

    for (const auto& candidate : entry->impls) {
        if (!candidate.impl || !candidate.impl->Available()) continue;
        if (!entry->selected_impl_id.empty() && candidate.impl_id == entry->selected_impl_id) continue;
        chain.push_back(candidate.impl);
    }
    return chain;
}

std::shared_ptr<ISubsystem> SubsystemRegistry::Resolve(StrView slot) const {
    const auto chain = ResolveChain(slot);
    return chain.empty() ? nullptr : chain.front();
}

std::vector<SubsystemInfo> SubsystemRegistry::List(StrView slot) const {
    const auto* entry = FindSlot(slot);
    if (!entry) return {};
    std::vector<SubsystemInfo> out;
    out.reserve(entry->impls.size());
    for (const auto& e : entry->impls) {
        out.push_back(SubsystemInfo{
            entry->slot,
            e.impl_id,
            e.priority,
            e.registration_order,
            e.impl ? e.impl->TypeTag() : StrID{},
            e.impl ? e.impl->Available() : false,
        });
    }
    return out;
}

std::vector<Str> SubsystemRegistry::ListSlots() const {
    std::vector<Str> out;
    out.reserve(m_slots.size());
    for (const auto& entry : m_slots) out.push_back(entry.slot);
    return out;
}

} // namespace openbof
