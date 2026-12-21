#include <engine/sim/luau_host.hpp>

#include <algorithm>
#include <utility>

namespace engine::sim {

StrView PrototypeRecord::writer(StrView field) const {
    if (writers.empty()) return {};
    if (auto edit = edits.find(Str(field)); edit != edits.end()) return writers.at(edit->second);
    return replacement ? writers.at(*replacement) : writers.back();
}

void PrototypeDb::upsert(PrototypeRecord record, StrView writer) {
    if (frozen_ || record.category.empty() || record.id.empty()) return;
    auto& dst = categories_[record.category][record.id];
    if (!writer.empty()) {
        record.writers = std::move(dst.writers);
        if (record.writers.empty() || record.writers.back() != writer) record.writers.emplace_back(writer);
        record.replacement = record.writers.size() - 1;
    }
    dst = std::move(record);
}

bool PrototypeDb::patch(StrView category, StrView id, const PrototypeRecord& delta, StrView writer) {
    if (frozen_) return false;
    const auto cat_it = categories_.find(Str(category));
    if (cat_it == categories_.end()) return false;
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

bool PrototypeDb::remove(StrView category, StrView id) {
    if (frozen_) return false;
    const auto cat_it = categories_.find(Str(category));
    if (cat_it == categories_.end()) return false;
    return cat_it->second.erase(Str(id)) > 0;
}

const PrototypeRecord* PrototypeDb::find(StrView category, StrView id) const noexcept {
    const auto cat_it = categories_.find(Str(category));
    if (cat_it == categories_.end()) return nullptr;
    const auto it = cat_it->second.find(Str(id));
    return it != cat_it->second.end() ? &it->second : nullptr;
}

usize PrototypeDb::count(StrView category) const noexcept {
    const auto cat_it = categories_.find(Str(category));
    return cat_it != categories_.end() ? cat_it->second.size() : 0u;
}

std::vector<Str> PrototypeDb::categories() const {
    std::vector<Str> keys;
    keys.reserve(categories_.size());
    for (const auto& [category, _] : categories_) keys.push_back(category);
    std::ranges::sort(keys);
    return keys;
}

std::vector<Str> PrototypeDb::ids(StrView category) const {
    std::vector<Str> keys;
    const auto it = categories_.find(Str(category));
    if (it == categories_.end()) return keys;
    keys.reserve(it->second.size());
    for (const auto& [id, _] : it->second) keys.push_back(id);
    std::ranges::sort(keys);
    return keys;
}

usize PrototypeDb::total_count() const noexcept {
    usize total = 0;
    for (const auto& [_, map] : categories_) {
        total += map.size();
    }
    return total;
}

void PrototypeDb::clear() {
    frozen_ = false;
    categories_.clear();
}

} // namespace engine::sim
