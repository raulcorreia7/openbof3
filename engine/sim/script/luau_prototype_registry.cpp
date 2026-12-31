#include <engine/core/bytes.hpp>
#include <engine/sim/luau_host.hpp>

#include "luau_internal.hpp"

#include <algorithm>
#include <tuple>

namespace sim {

void PrototypeRegistryMap::SyncFromPrototypes(const PrototypeDb& db) {
    for (auto& [_, table] : m_categories) {
        for (auto& entry : table.active) entry.second = false;
    }
    for (const Str& cat : db.Categories()) {
        auto& table = m_categories[cat];
        for (const Str& id : db.Ids(cat)) {
            if (table.str_to_num.contains(id)) {
                table.active.insert_or_assign(id, true);
                continue;
            }
            const u32 assigned = table.next_id++;
            table.str_to_num.emplace(id, assigned);
            table.num_to_str.emplace(assigned, id);
            table.active.emplace(id, true);
        }
    }
}

Opt<u32> PrototypeRegistryMap::FindNumericId(StrView category, StrView string_id) const noexcept {
    const auto cit = m_categories.find(Str(category));
    if (cit == m_categories.end()) return std::nullopt;
    const auto it = cit->second.str_to_num.find(Str(string_id));
    return it != cit->second.str_to_num.end() ? Opt<u32>{it->second} : std::nullopt;
}

Opt<StrView> PrototypeRegistryMap::FindStringId(StrView category, u32 numeric_id) const noexcept {
    const auto cit = m_categories.find(Str(category));
    if (cit == m_categories.end()) return std::nullopt;
    const auto it = cit->second.num_to_str.find(numeric_id);
    return it != cit->second.num_to_str.end() ? Opt<StrView>{it->second} : std::nullopt;
}

bool PrototypeRegistryMap::IsActive(StrView category, StrView string_id) const noexcept {
    const auto cit = m_categories.find(Str(category));
    if (cit == m_categories.end()) return false;
    const auto it = cit->second.active.find(Str(string_id));
    return it != cit->second.active.end() && it->second;
}

usize PrototypeRegistryMap::ActiveCount() const noexcept {
    usize total = 0u;
    for (const auto& [_, table] : m_categories) {
        for (const auto& entry : table.active) {
            if (entry.second) ++total;
        }
    }
    return total;
}

usize PrototypeRegistryMap::TotalCount() const noexcept {
    usize total = 0u;
    for (const auto& [_, table] : m_categories) total += table.str_to_num.size();
    return total;
}

std::vector<PrototypeRegistryEntry> PrototypeRegistryMap::Entries() const {
    std::vector<PrototypeRegistryEntry> out;
    out.reserve(TotalCount());
    for (const auto& [cat, table] : m_categories) {
        for (const auto& [id, num] : table.str_to_num) {
            const auto ait = table.active.find(id);
            out.push_back(PrototypeRegistryEntry{cat, id, num, ait != table.active.end() && ait->second});
        }
    }
    std::ranges::sort(out, [](const PrototypeRegistryEntry& a, const PrototypeRegistryEntry& b) {
        return std::tie(a.category, a.string_id) < std::tie(b.category, b.string_id);
    });
    return out;
}

std::vector<core::byte> PrototypeRegistryMap::CanonicalBytes() const {
    const auto entries = Entries();
    std::vector<core::byte> out;
    internal::AppendLengthPrefixed(out, "sim.registry.map");
    core::AppendLe(out, static_cast<u64>(entries.size()));
    for (const PrototypeRegistryEntry& entry : entries) {
        internal::AppendLengthPrefixed(out, entry.category);
        internal::AppendLengthPrefixed(out, entry.string_id);
        core::AppendLe(out, entry.numeric_id);
        out.push_back(static_cast<core::byte>(entry.active ? 1u : 0u));
    }
    return out;
}

core::SHA256Digest PrototypeRegistryMap::Digest() const {
    return core::Sha256(core::ByteSpan{CanonicalBytes()});
}

Expected<void, Str> PrototypeRegistryMap::Deserialize(core::ByteSpan encoded) {
    core::ByteReader r{encoded};
    const auto read_str = [&](Str& out) -> bool {
        const auto len = r.Le<u64>();
        if (!len || *len > r.Remaining()) return false;
        const auto slice = r.Take(static_cast<usize>(*len));
        if (!slice) return false;
        out.assign(reinterpret_cast<const char*>(slice->data()), slice->size());
        return true;
    };
    Str tag;
    if (!read_str(tag) || tag != "sim.registry.map") {
        return std::unexpected(Str{"invalid prototype registry map header"});
    }
    const auto count = r.Le<u64>();
    if (!count) return std::unexpected(Str{"truncated prototype registry map count"});

    ankerl::unordered_dense::map<Str, CategoryTable> staged;
    for (u64 i = 0u; i < *count; ++i) {
        Str cat;
        Str id;
        if (!read_str(cat) || !read_str(id)) return std::unexpected(Str{"truncated prototype registry entry"});
        const auto num = r.Le<u32>();
        const auto active_raw = r.Le<u8>();
        if (!num || !active_raw || *num == 0u || (*active_raw != 0u && *active_raw != 1u)) {
            return std::unexpected(Str{"invalid prototype registry entry"});
        }
        auto& table = staged[cat];
        if (!table.str_to_num.emplace(id, *num).second || !table.num_to_str.emplace(*num, id).second) {
            return std::unexpected(Str{"duplicate prototype registry entry"});
        }
        table.active.emplace(std::move(id), *active_raw != 0u);
        if (*num >= table.next_id) table.next_id = *num + 1u;
    }
    if (r.Remaining() != 0u) return std::unexpected(Str{"trailing bytes in prototype registry map"});
    m_categories = std::move(staged);
    return {};
}

void PrototypeRegistryMap::Clear() noexcept {
    m_categories.clear();
}

} // namespace sim
