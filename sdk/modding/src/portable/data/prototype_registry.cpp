#include <openbof/modding/prototype_registry.hpp>

#include <algorithm>
#include <utility>

namespace openbof::modding {

PrototypeRegistry::PrototypeRegistry() {
    register_builtin_schemas();
}

PrototypeHandle PrototypeRegistry::allocate_slot(Prototype proto) {
    const auto idx = static_cast<u32>(slots_.size());
    const Str cat = proto.category;
    const Str id = proto.id;
    slots_.push_back(Slot{std::move(proto), true});
    index_[cat][id] = idx;
    return PrototypeHandle{idx};
}

Expected<PrototypeHandle, std::vector<ValidationIssue>> PrototypeRegistry::register_prototype(Prototype proto) {
    if (frozen_) {
        return std::unexpected(std::vector<ValidationIssue>{ValidationIssue{
            ValidationSeverity::Error, proto.category, proto.id, {}, "cannot register prototype: registry is frozen"}});
    }

    auto issues = validate_single(proto);
    if (!issues.empty()) {
        return std::unexpected(std::move(issues));
    }

    if (const auto cat_it = index_.find(proto.category); cat_it != index_.end() && cat_it->second.contains(proto.id)) {
        return std::unexpected(std::vector<ValidationIssue>{
            ValidationIssue{ValidationSeverity::Error, proto.category, proto.id, "id",
                            "duplicate prototype '" + proto.category + ":" + proto.id + "'"}});
    }

    proto.revision = 1;
    return allocate_slot(std::move(proto));
}

Expected<PrototypeHandle, std::vector<ValidationIssue>> PrototypeRegistry::upsert_prototype(Prototype proto) {
    if (frozen_) {
        return std::unexpected(std::vector<ValidationIssue>{ValidationIssue{
            ValidationSeverity::Error, proto.category, proto.id, {}, "cannot upsert prototype: registry is frozen"}});
    }

    auto issues = validate_single(proto);
    if (!issues.empty()) {
        return std::unexpected(std::move(issues));
    }

    prepare_replacement(proto);
    return publish(std::move(proto));
}

void PrototypeRegistry::prepare_replacement(Prototype& next) const {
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

PrototypeHandle PrototypeRegistry::publish(Prototype next) {
    const auto handle = handle_of(next.category, next.id);
    if (!handle) return allocate_slot(std::move(next));
    slots_[handle.index].proto = std::move(next);
    return handle;
}

Expected<usize, std::vector<ValidationIssue>> PrototypeRegistry::apply(PrototypeBatch batch) {
    if (frozen_)
        return std::unexpected(std::vector<ValidationIssue>{
            {ValidationSeverity::Error, {}, {}, {}, "cannot apply changes: registry is frozen"}});

    const usize count = batch.definitions.size() + batch.patches.size();
    std::vector<ValidationIssue> issues;
    auto validate = [&](const Prototype& proto) {
        auto errors = validate_single(proto);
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
        prepare_replacement(row);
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
    for (auto& row : rows) publish(std::move(row));
    return count;
}

Expected<void, std::vector<ValidationIssue>>
PrototypeRegistry::patch_prototype(StrView category, StrView id, const PrototypeFieldMap& delta, StrView mod_id) {
    if (frozen_) {
        return std::unexpected(std::vector<ValidationIssue>{ValidationIssue{
            ValidationSeverity::Error, Str(category), Str(id), {}, "cannot patch prototype: registry is frozen"}});
    }

    const auto cat_it = index_.find(category);
    if (cat_it == index_.end()) {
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
    Prototype candidate = slots_[id_it->second].proto;
    for (const auto& [k, v] : delta) {
        candidate.fields.insert_or_assign(k, v);
    }
    auto issues = validate_single(candidate);
    if (!issues.empty()) {
        return std::unexpected(std::move(issues));
    }

    if (!mod_id.empty()) {
        candidate.override_history.emplace_back(mod_id);
    }
    candidate.revision += 1u;
    slots_[id_it->second].proto = std::move(candidate);
    return {};
}

Expected<bool, ValidationIssue> PrototypeRegistry::remove_prototype(StrView category, StrView id) {
    if (frozen_) {
        return std::unexpected(ValidationIssue{
            ValidationSeverity::Error, Str(category), Str(id), {}, "cannot remove prototype: registry is frozen"});
    }
    const auto cat_it = index_.find(category);
    if (cat_it == index_.end()) return false;
    const auto id_it = cat_it->second.find(id);
    if (id_it == cat_it->second.end()) return false;
    slots_[id_it->second].alive = false;
    cat_it->second.erase(id_it);
    return true;
}

Expected<void, std::vector<ValidationIssue>> PrototypeRegistry::freeze() {
    auto issues = validate_references();
    if (!issues.empty()) {
        return std::unexpected(std::move(issues));
    }
    frozen_ = true;
    return {};
}

const Prototype* PrototypeRegistry::find(StrView category, StrView id) const noexcept {
    return get(handle_of(category, id));
}

const Prototype* PrototypeRegistry::find(PrototypeCategory category, StrView id) const noexcept {
    return find(category_name(category), id);
}

const Prototype* PrototypeRegistry::get(PrototypeHandle handle) const noexcept {
    if (!handle.valid() || handle.index >= slots_.size()) return nullptr;
    const Slot& slot = slots_[handle.index];
    return slot.alive ? &slot.proto : nullptr;
}

PrototypeHandle PrototypeRegistry::handle_of(StrView category, StrView id) const noexcept {
    const auto cat_it = index_.find(category);
    if (cat_it == index_.end()) return PrototypeHandle{};
    const auto id_it = cat_it->second.find(id);
    if (id_it == cat_it->second.end()) return PrototypeHandle{};
    return PrototypeHandle{id_it->second};
}

usize PrototypeRegistry::count(StrView category) const noexcept {
    const auto cat_it = index_.find(category);
    return cat_it != index_.end() ? cat_it->second.size() : 0u;
}

usize PrototypeRegistry::count(PrototypeCategory category) const noexcept {
    return count(category_name(category));
}

usize PrototypeRegistry::total_count() const noexcept {
    usize total = 0;
    for (const auto& [_, id_map] : index_) {
        total += id_map.size();
    }
    return total;
}

std::vector<Str> PrototypeRegistry::categories() const {
    std::vector<Str> out;
    out.reserve(index_.size());
    for (const auto& [cat, id_map] : index_) {
        if (!id_map.empty()) out.push_back(cat);
    }
    std::ranges::sort(out);
    return out;
}

std::vector<Str> PrototypeRegistry::ids(StrView category) const {
    std::vector<Str> out;
    const auto cat_it = index_.find(category);
    if (cat_it == index_.end()) return out;
    out.reserve(cat_it->second.size());
    for (const auto& [id, _] : cat_it->second) {
        out.push_back(id);
    }
    std::ranges::sort(out);
    return out;
}

std::vector<Str> PrototypeRegistry::ids(PrototypeCategory category) const {
    return ids(category_name(category));
}

void PrototypeRegistry::clear() {
    frozen_ = false;
    slots_.clear();
    index_.clear();
}

} // namespace openbof::modding
