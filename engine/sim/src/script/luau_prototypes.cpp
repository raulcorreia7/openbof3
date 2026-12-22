#include <engine/sim/luau_host.hpp>

#include <algorithm>
#include <utility>

namespace sim {

StrView PrototypeRecord::Writer(StrView field) const {
    if (writers.empty()) return {};
    if (auto edit = edits.find(Str(field)); edit != edits.end()) return writers.at(edit->second);
    return replacement ? writers.at(*replacement) : writers.back();
}

void PrototypeDb::Upsert(PrototypeRecord record, StrView writer) {
    if (m_frozen || record.category.empty() || record.id.empty()) return;
    auto& dst = m_categories[record.category][record.id];
    if (!writer.empty()) {
        record.writers = std::move(dst.writers);
        if (record.writers.empty() || record.writers.back() != writer) record.writers.emplace_back(writer);
        record.replacement = record.writers.size() - 1;
    }
    dst = std::move(record);
}

bool PrototypeDb::Patch(StrView category, StrView id, const PrototypeRecord& delta, StrView writer) {
    if (m_frozen) return false;
    const auto cat_it = m_categories.find(Str(category));
    if (cat_it == m_categories.end()) return false;
    const auto it = cat_it->second.find(Str(id));
    if (it == cat_it->second.end()) return false;

    PrototypeRecord& dst = it->second;
    // A later data phase can change the type. Only the last value reaches schema validation.
    const auto apply = [&](const auto& values, auto& target, auto& first, auto& second) {
        for (const auto& [key, value] : values) {
            if (!writer.empty()) {
                if (dst.writers.empty() || dst.writers.back() != writer) dst.writers.emplace_back(writer);
                dst.edits.insert_or_assign(key, dst.writers.size() - 1);
            }
            first.erase(key);
            second.erase(key);
            target.insert_or_assign(key, value);
        }
    };
    apply(delta.numbers, dst.numbers, dst.strings, dst.flags);
    apply(delta.strings, dst.strings, dst.numbers, dst.flags);
    apply(delta.flags, dst.flags, dst.numbers, dst.strings);
    return true;
}

bool PrototypeDb::Remove(StrView category, StrView id) {
    if (m_frozen) return false;
    const auto cat_it = m_categories.find(Str(category));
    if (cat_it == m_categories.end()) return false;
    return cat_it->second.erase(Str(id)) > 0;
}

const PrototypeRecord* PrototypeDb::find(StrView category, StrView id) const noexcept {
    const auto cat_it = m_categories.find(Str(category));
    if (cat_it == m_categories.end()) return nullptr;
    const auto it = cat_it->second.find(Str(id));
    return it != cat_it->second.end() ? &it->second : nullptr;
}

usize PrototypeDb::Count(StrView category) const noexcept {
    const auto cat_it = m_categories.find(Str(category));
    return cat_it != m_categories.end() ? cat_it->second.size() : 0u;
}

std::vector<Str> PrototypeDb::Categories() const {
    std::vector<Str> keys;
    keys.reserve(m_categories.size());
    for (const auto& [category, _] : m_categories) keys.push_back(category);
    std::ranges::sort(keys);
    return keys;
}

std::vector<Str> PrototypeDb::Ids(StrView category) const {
    std::vector<Str> keys;
    const auto it = m_categories.find(Str(category));
    if (it == m_categories.end()) return keys;
    keys.reserve(it->second.size());
    for (const auto& [id, _] : it->second) keys.push_back(id);
    std::ranges::sort(keys);
    return keys;
}

usize PrototypeDb::TotalCount() const noexcept {
    usize total = 0;
    for (const auto& [_, map] : m_categories) {
        total += map.size();
    }
    return total;
}

void PrototypeDb::clear() {
    m_frozen = false;
    m_categories.clear();
}

} // namespace sim
