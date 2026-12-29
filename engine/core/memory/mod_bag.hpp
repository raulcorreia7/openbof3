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
    struct FlatEntry {
        StrView mod_id;
        StrView key;
        const ModValue* value = nullptr;
    };

    ModBag() = default;

    void Set(StrView mod_id, StrView key, ModValue value) {
        if (mod_id.empty() || key.empty()) return;
        const auto it = m_entries.find(PairView{mod_id, key});
        if (it != m_entries.end()) {
            it->second = std::move(value);
            return;
        }
        m_entries.emplace(PairKey{Str{mod_id}, Str{key}}, std::move(value));
    }

    void SetInt(StrView mod_id, StrView key, i64 value) { Set(mod_id, key, ModValue{value}); }
    void SetScriptInt(StrView mod_id, StrView key, i64 value) { Set(mod_id, key, ModValue{ClampScriptSafeInt(value)}); }

    [[nodiscard]] const ModValue* Find(StrView mod_id, StrView key) const noexcept {
        const auto it = m_entries.find(PairView{mod_id, key});
        return it != m_entries.end() ? &it->second : nullptr;
    }

    bool Erase(StrView mod_id, StrView key) {
        const auto it = m_entries.find(PairView{mod_id, key});
        if (it == m_entries.end()) return false;
        m_entries.erase(it);
        return true;
    }

    bool ClearMod(StrView mod_id) {
        bool removed = false;
        for (auto it = m_entries.begin(); it != m_entries.end();) {
            if (it->first.mod_id == mod_id) {
                it = m_entries.erase(it);
                removed = true;
            } else {
                ++it;
            }
        }
        return removed;
    }

    void Clear() noexcept { m_entries.clear(); }

    [[nodiscard]] usize ModCount() const {
        if (m_entries.empty()) return 0u;
        ankerl::unordered_dense::set<StrView> mods;
        for (const auto& [k, _] : m_entries) mods.insert(StrView{k.mod_id});
        return mods.size();
    }
    [[nodiscard]] bool Empty() const noexcept { return m_entries.empty(); }

    // Produces entries sorted lexicographically by (mod_id, key) for reproducible saves.
    [[nodiscard]] std::vector<FlatEntry> SortedEntries() const {
        std::vector<FlatEntry> out;
        out.reserve(m_entries.size());
        for (const auto& [k, val] : m_entries) {
            out.push_back(FlatEntry{StrView{k.mod_id}, StrView{k.key}, &val});
        }
        std::ranges::sort(out, [](const FlatEntry& a, const FlatEntry& b) noexcept {
            if (a.mod_id != b.mod_id) return a.mod_id < b.mod_id;
            return a.key < b.key;
        });
        return out;
    }

private:
    struct PairKey {
        Str mod_id;
        Str key;
    };

    struct PairView {
        StrView mod_id;
        StrView key;
    };

    struct PairHash {
        using is_transparent = void;
        using is_avalanching = void;

        [[nodiscard]] usize operator()(const PairView& k) const noexcept {
            const u64 h1 = ankerl::unordered_dense::hash<StrView>{}(k.mod_id);
            const u64 h2 = ankerl::unordered_dense::hash<StrView>{}(k.key);
            return static_cast<usize>(h1 ^ (h2 + 0x9E3779B97F4A7C15ULL + (h1 << 6u) + (h1 >> 2u)));
        }

        [[nodiscard]] usize operator()(const PairKey& k) const noexcept {
            return (*this)(PairView{StrView{k.mod_id}, StrView{k.key}});
        }
    };

    struct PairEq {
        using is_transparent = void;

        [[nodiscard]] bool operator()(const PairKey& a, const PairKey& b) const noexcept {
            return a.mod_id == b.mod_id && a.key == b.key;
        }
        [[nodiscard]] bool operator()(const PairKey& a, const PairView& b) const noexcept {
            return a.mod_id == b.mod_id && a.key == b.key;
        }
        [[nodiscard]] bool operator()(const PairView& a, const PairKey& b) const noexcept {
            return a.mod_id == b.mod_id && a.key == b.key;
        }
    };

    ankerl::unordered_dense::map<PairKey, ModValue, PairHash, PairEq> m_entries{};
};

} // namespace core::memory
