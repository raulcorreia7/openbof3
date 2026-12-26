#pragma once

// Per-entity isolated mod property bag keyed by (mod_id, key) with deterministic
// sorted iteration for save serialization and 53-bit script-safe integer clamping.

#include <engine/core/memory/string_map.hpp>
#include <engine/core/scalars.hpp>
#include <engine/core/strings.hpp>

#include <algorithm>
#include <utility>
#include <variant>
#include <vector>

namespace core::memory {

// Largest exact integer magnitude representable in IEEE-754 binary64 / scripting numbers.
inline constexpr i64 kScriptSafeIntMax = (i64{1} << 53) - 1;
inline constexpr i64 kScriptSafeIntMin = -kScriptSafeIntMax;

using ModValue = std::variant<bool, i64, f64, Str>;

[[nodiscard]] constexpr i64 ClampScriptSafeInt(i64 value) noexcept {
    if (value > kScriptSafeIntMax) return kScriptSafeIntMax;
    if (value < kScriptSafeIntMin) return kScriptSafeIntMin;
    return value;
}

class ModBag {
public:
    using NamespaceMap = StringMap<ModValue>;

    struct FlatEntry {
        StrView mod_id;
        StrView key;
        const ModValue* value = nullptr;
    };

    ModBag() = default;

    void Set(StrView mod_id, StrView key, ModValue value) {
        if (mod_id.empty() || key.empty()) return;
        auto& ns = m_namespaces[Str{mod_id}];
        ns.insert_or_assign(Str{key}, std::move(value));
    }

    void SetInt(StrView mod_id, StrView key, i64 value) { Set(mod_id, key, ModValue{value}); }
    void SetScriptInt(StrView mod_id, StrView key, i64 value) { Set(mod_id, key, ModValue{ClampScriptSafeInt(value)}); }

    [[nodiscard]] const ModValue* Find(StrView mod_id, StrView key) const noexcept {
        const auto ns_it = m_namespaces.find(mod_id);
        if (ns_it == m_namespaces.end()) return nullptr;
        const auto val_it = ns_it->second.find(key);
        if (val_it == ns_it->second.end()) return nullptr;
        return &val_it->second;
    }

    bool Erase(StrView mod_id, StrView key) {
        const auto ns_it = m_namespaces.find(mod_id);
        if (ns_it == m_namespaces.end()) return false;
        const bool removed = ns_it->second.erase(Str{key}) > 0u;
        if (ns_it->second.empty()) m_namespaces.erase(ns_it);
        return removed;
    }

    bool ClearMod(StrView mod_id) {
        const auto ns_it = m_namespaces.find(mod_id);
        if (ns_it == m_namespaces.end()) return false;
        m_namespaces.erase(ns_it);
        return true;
    }

    void Clear() noexcept { m_namespaces.clear(); }

    [[nodiscard]] usize ModCount() const noexcept { return m_namespaces.size(); }
    [[nodiscard]] bool Empty() const noexcept { return m_namespaces.empty(); }

    // Produces entries sorted lexicographically by (mod_id, key) for reproducible saves.
    [[nodiscard]] std::vector<FlatEntry> SortedEntries() const {
        std::vector<FlatEntry> out;
        for (const auto& [mod_id, map] : m_namespaces) {
            for (const auto& [key, val] : map) {
                out.push_back(FlatEntry{StrView{mod_id}, StrView{key}, &val});
            }
        }
        std::ranges::sort(out, [](const FlatEntry& a, const FlatEntry& b) noexcept {
            if (a.mod_id != b.mod_id) return a.mod_id < b.mod_id;
            return a.key < b.key;
        });
        return out;
    }

private:
    StringMap<NamespaceMap> m_namespaces{};
};

} // namespace core::memory
