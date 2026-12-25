#include <openbof/modding/prototype_registry.hpp>

#include <algorithm>
#include <utility>

namespace openbof::modding {

PrototypeRegistry::PrototypeRegistry() {
    RegisterBuiltinSchemas();
}

PrototypeHandle PrototypeRegistry::AllocateSlot(Prototype proto) {
    const auto idx = static_cast<u32>(m_slots.size());
    const Str cat = proto.category;
    const Str id = proto.id;
    m_slots.push_back(Slot{std::move(proto), true});
    m_index[cat][id] = idx;
    return PrototypeHandle{idx};
}

Expected<PrototypeHandle, std::vector<ValidationIssue>> PrototypeRegistry::RegisterPrototype(Prototype proto) {
    if (m_frozen) {
        return std::unexpected(std::vector<ValidationIssue>{ValidationIssue{
            ValidationSeverity::Error, proto.category, proto.id, {}, "cannot register prototype: registry is frozen"}});
    }

    auto issues = ValidateSingle(proto);
    if (!issues.empty()) {
        return std::unexpected(std::move(issues));
    }

    if (const auto cat_it = m_index.find(proto.category);
        cat_it != m_index.end() && cat_it->second.contains(proto.id)) {
        return std::unexpected(std::vector<ValidationIssue>{
            ValidationIssue{ValidationSeverity::Error, proto.category, proto.id, "id",
                            "duplicate prototype '" + proto.category + ":" + proto.id + "'"}});
    }

    proto.revision = 1;
    return AllocateSlot(std::move(proto));
}

Expected<PrototypeHandle, std::vector<ValidationIssue>> PrototypeRegistry::UpsertPrototype(Prototype proto) {
    if (m_frozen) {
        return std::unexpected(std::vector<ValidationIssue>{ValidationIssue{
            ValidationSeverity::Error, proto.category, proto.id, {}, "cannot upsert prototype: registry is frozen"}});
    }

    auto issues = ValidateSingle(proto);
    if (!issues.empty()) {
        return std::unexpected(std::move(issues));
    }

    PrepareReplacement(proto);
    return Publish(std::move(proto));
}

void PrototypeRegistry::PrepareReplacement(Prototype& next) const {
    next.revision = 1u + static_cast<u32>(next.override_history.size());
    const auto* old = find(next.category, next.id);
    if (!old) return;

    auto history = old->override_history;
    if (!next.source_mod.empty()) history.push_back(next.source_mod);
    history.insert(history.end(), next.override_history.begin(), next.override_history.end());
    next.override_history = std::move(history);
    if (!old->source_mod.empty()) next.source_mod = old->source_mod;
    next.revision += old->revision;
}

PrototypeHandle PrototypeRegistry::Publish(Prototype next) {
    const auto handle = HandleOf(next.category, next.id);
    if (!handle) return AllocateSlot(std::move(next));
    m_slots[handle.index].proto = std::move(next);
    return handle;
}

Expected<usize, std::vector<ValidationIssue>> PrototypeRegistry::Apply(PrototypeBatch batch) {
    if (m_frozen)
        return std::unexpected(std::vector<ValidationIssue>{
            {ValidationSeverity::Error, {}, {}, {}, "cannot apply changes: registry is frozen"}});

    const usize count = batch.definitions.size() + batch.patches.size();
    std::vector<ValidationIssue> issues;
    auto validate = [&](const Prototype& proto) {
        auto errors = ValidateSingle(proto);
        issues.insert(issues.end(), errors.begin(), errors.end());
    };

    // Only touched rows need a private copy. Patches see all earlier edits in this batch.
    auto& rows = batch.definitions;
    ankerl::unordered_dense::map<std::pair<Str, Str>, usize> pending;
    pending.reserve(count);
    for (usize index = 0; index < rows.size(); ++index) {
        auto& row = rows[index];
        if (!pending.emplace(std::pair{row.category, row.id}, index).second) {
            issues.push_back({ValidationSeverity::Error, row.category, row.id, "id",
                              "duplicate prototype '" + row.category + ":" + row.id + "'"});
            continue;
        }
        validate(row);
        PrepareReplacement(row);
    }
    for (auto& patch : batch.patches) {
        const auto key = std::pair{patch.category, patch.id};
        auto it = pending.find(key);
        if (it == pending.end()) {
            const auto* old = find(patch.category, patch.id);
            if (!old) {
                issues.push_back({ValidationSeverity::Error, patch.category, patch.id, "id",
                                  "override target '" + patch.category + ":" + patch.id + "' does not exist"});
                continue;
            }
            it = pending.emplace(key, rows.size()).first;
            rows.push_back(*old);
        }
        auto& row = rows[it->second];
        for (auto& [name, value] : patch.fields) row.fields.insert_or_assign(name, std::move(value));
        validate(row);
        if (!patch.source_mod.empty()) row.override_history.push_back(std::move(patch.source_mod));
        ++row.revision;
    }
    if (!issues.empty()) return std::unexpected(std::move(issues));
    for (auto& row : rows) Publish(std::move(row));
    return count;
}

Expected<void, std::vector<ValidationIssue>>
PrototypeRegistry::PatchPrototype(StrView category, StrView id, const PrototypeFieldMap& delta, StrView mod_id) {
    if (m_frozen) {
        return std::unexpected(std::vector<ValidationIssue>{ValidationIssue{
            ValidationSeverity::Error, Str(category), Str(id), {}, "cannot patch prototype: registry is frozen"}});
    }

    const auto cat_it = m_index.find(category);
    if (cat_it == m_index.end()) {
        return std::unexpected(
            std::vector<ValidationIssue>{ValidationIssue{ValidationSeverity::Error,
                                                         Str(category),
                                                         Str(id),
                                                         {},
                                                         "unknown prototype category '" + Str(category) + "'"}});
    }
    const auto id_it = cat_it->second.find(id);
    if (id_it == cat_it->second.end()) {
        return std::unexpected(std::vector<ValidationIssue>{
            ValidationIssue{ValidationSeverity::Error, Str(category), Str(id), "id",
                            "cannot patch missing prototype '" + Str(category) + ":" + Str(id) + "'"}});
    }

    // Clone and validate atomically so failed patches never corrupt live data.
    Prototype candidate = m_slots[id_it->second].proto;
    for (const auto& [k, v] : delta) {
        candidate.fields.insert_or_assign(k, v);
    }
    auto issues = ValidateSingle(candidate);
    if (!issues.empty()) {
        return std::unexpected(std::move(issues));
    }

    if (!mod_id.empty()) {
        candidate.override_history.emplace_back(mod_id);
    }
    candidate.revision += 1u;
    m_slots[id_it->second].proto = std::move(candidate);
    return {};
}

Expected<bool, ValidationIssue> PrototypeRegistry::RemovePrototype(StrView category, StrView id) {
    if (m_frozen) {
        return std::unexpected(ValidationIssue{
            ValidationSeverity::Error, Str(category), Str(id), {}, "cannot remove prototype: registry is frozen"});
    }
    const auto cat_it = m_index.find(category);
    if (cat_it == m_index.end()) return false;
    const auto id_it = cat_it->second.find(id);
    if (id_it == cat_it->second.end()) return false;
    m_slots[id_it->second].alive = false;
    cat_it->second.erase(id_it);
    return true;
}

Expected<void, std::vector<ValidationIssue>> PrototypeRegistry::Freeze() {
    auto issues = ValidateReferences();
    if (!issues.empty()) {
        return std::unexpected(std::move(issues));
    }
    m_frozen = true;
    return {};
}

const Prototype* PrototypeRegistry::find(StrView category, StrView id) const noexcept {
    return get(HandleOf(category, id));
}

const Prototype* PrototypeRegistry::find(PrototypeCategory category, StrView id) const noexcept {
    return find(CategoryName(category), id);
}

const Prototype* PrototypeRegistry::get(PrototypeHandle handle) const noexcept {
    if (!handle.Valid() || handle.index >= m_slots.size()) return nullptr;
    const Slot& slot = m_slots[handle.index];
    return slot.alive ? &slot.proto : nullptr;
}

PrototypeHandle PrototypeRegistry::HandleOf(StrView category, StrView id) const noexcept {
    const auto cat_it = m_index.find(category);
    if (cat_it == m_index.end()) return PrototypeHandle{};
    const auto id_it = cat_it->second.find(id);
    if (id_it == cat_it->second.end()) return PrototypeHandle{};
    return PrototypeHandle{id_it->second};
}

usize PrototypeRegistry::Count(StrView category) const noexcept {
    const auto cat_it = m_index.find(category);
    return cat_it != m_index.end() ? cat_it->second.size() : 0u;
}

usize PrototypeRegistry::Count(PrototypeCategory category) const noexcept {
    return Count(CategoryName(category));
}

usize PrototypeRegistry::TotalCount() const noexcept {
    usize total = 0;
    for (const auto& [_, id_map] : m_index) {
        total += id_map.size();
    }
    return total;
}

std::vector<Str> PrototypeRegistry::Categories() const {
    std::vector<Str> out;
    out.reserve(m_index.size());
    for (const auto& [cat, id_map] : m_index) {
        if (!id_map.empty()) out.push_back(cat);
    }
    std::ranges::sort(out);
    return out;
}

std::vector<Str> PrototypeRegistry::Ids(StrView category) const {
    std::vector<Str> out;
    const auto cat_it = m_index.find(category);
    if (cat_it == m_index.end()) return out;
    out.reserve(cat_it->second.size());
    for (const auto& [id, _] : cat_it->second) {
        out.push_back(id);
    }
    std::ranges::sort(out);
    return out;
}

std::vector<Str> PrototypeRegistry::Ids(PrototypeCategory category) const {
    return Ids(CategoryName(category));
}

void PrototypeRegistry::clear() {
    m_frozen = false;
    m_slots.clear();
    m_index.clear();
}

} // namespace openbof::modding
