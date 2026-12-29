#include <bof3/systems/core/catalog_view.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <utility>

namespace bof3::core {
namespace internal {

using ::core::u8;

constexpr u64 kFnvOffset = 14695981039346656037ULL;
constexpr u64 kFnvPrime = 1099511628211ULL;
constexpr u64 kCategorySeparator = 0xFFu;

[[nodiscard]] u64 HashCategoryAndId(StrView category, StrView str_id) noexcept {
    u64 h = kFnvOffset;
    for (const char c : category) {
        h = (h ^ static_cast<u8>(c)) * kFnvPrime;
    }
    h = (h ^ kCategorySeparator) * kFnvPrime;
    for (const char c : str_id) {
        h = (h ^ static_cast<u8>(c)) * kFnvPrime;
    }
    return h;
}

[[nodiscard]] Opt<u32> ParseUnsigned(StrView text) noexcept {
    if (text.empty()) return {};
    u32 val = 0u;
    const auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), val);
    if (ec != std::errc{} || ptr != text.data() + text.size()) return {};
    return val;
}

[[nodiscard]] Opt<u32> ParseRetailSuffix(StrView category, StrView id) noexcept {
    constexpr std::array<std::pair<StrView, StrView>, 7u> kPrefixes{{
        {"ability", "ability_"},
        {"item", "item_"},
        {"equipment", "equip_"},
        {"enemy", "enemy_"},
        {"shop", "shop_"},
        {"boss", "boss_"},
        {"boss", "boss"},
    }};
    for (const auto& [cat, pfx] : kPrefixes) {
        if (category == cat && id.starts_with(pfx)) {
            if (const auto parsed = ParseUnsigned(id.substr(pfx.size()))) return parsed;
        }
    }
    constexpr StrView kMagicPrefix = "magic";
    if (category == "spell" && id.starts_with(kMagicPrefix)) {
        return ParseUnsigned(id.substr(kMagicPrefix.size()));
    }
    return {};
}

[[nodiscard]] Opt<u32> ExtractExplicitNumericId(const sim::PrototypeRecord& rec) noexcept {
    for (const StrView key : {"index", "boss_id", "magic_id"}) {
        if (const auto it = rec.numbers.find(Str{key});
            it != rec.numbers.end() && std::isfinite(it->second) && it->second >= 0.0) {
            return static_cast<u32>(std::llround(it->second));
        }
    }
    return ParseRetailSuffix(rec.category, rec.id);
}

} // namespace internal

u32 StableIdRegistry::DeterministicCustomId(StrView category, StrView str_id) noexcept {
    const u64 h = internal::HashCategoryAndId(category, str_id);
    return kCustomIdBase + static_cast<u32>(h % kCustomIdSpan);
}

u32 StableIdRegistry::Register(StrView category, StrView str_id, Opt<u32> explicit_numeric_id) {
    auto& tbl = m_categories[Str{category}];
    if (const auto it = tbl.str_to_num.find(Str{str_id}); it != tbl.str_to_num.end()) {
        return it->second;
    }
    u32 assigned = 0u;
    if (explicit_numeric_id.has_value() && !tbl.num_to_str.contains(*explicit_numeric_id)) {
        assigned = *explicit_numeric_id;
    } else {
        const u32 base_offset = DeterministicCustomId(category, str_id) - kCustomIdBase;
        for (u32 probe = 0u; probe < kCustomIdSpan; ++probe) {
            const u32 cand = kCustomIdBase + ((base_offset + probe) % kCustomIdSpan);
            if (!tbl.num_to_str.contains(cand)) {
                assigned = cand;
                break;
            }
        }
    }
    tbl.str_to_num.emplace(Str{str_id}, assigned);
    tbl.num_to_str.emplace(assigned, Str{str_id});
    return assigned;
}

void StableIdRegistry::RegisterFromCatalog(const sim::PrototypeDb& db) {
    auto categories = db.Categories();
    std::ranges::sort(categories);
    for (const Str& cat : categories) {
        auto ids = db.Ids(cat);
        std::ranges::sort(ids);
        // Reserve explicit retail numeric IDs before hashing custom mod IDs.
        for (const Str& id : ids) {
            const auto* rec = db.find(cat, id);
            if (rec == nullptr) continue;
            if (const auto num = internal::ExtractExplicitNumericId(*rec); num.has_value()) {
                (void)Register(cat, id, num);
            }
        }
        for (const Str& id : ids) {
            if (!FindNumericId(cat, id).has_value()) {
                (void)Register(cat, id, {});
            }
        }
    }
}

Opt<u32> StableIdRegistry::FindNumericId(StrView category, StrView str_id) const noexcept {
    const auto cat_it = m_categories.find(Str{category});
    if (cat_it == m_categories.end()) return {};
    const auto it = cat_it->second.str_to_num.find(Str{str_id});
    if (it == cat_it->second.str_to_num.end()) return {};
    return it->second;
}

Opt<StrView> StableIdRegistry::FindStringId(StrView category, u32 numeric_id) const noexcept {
    const auto cat_it = m_categories.find(Str{category});
    if (cat_it == m_categories.end()) return {};
    const auto it = cat_it->second.num_to_str.find(numeric_id);
    if (it == cat_it->second.num_to_str.end()) return {};
    return it->second;
}

usize StableIdRegistry::Count(StrView category) const noexcept {
    const auto cat_it = m_categories.find(Str{category});
    return cat_it == m_categories.end() ? 0u : cat_it->second.str_to_num.size();
}

void StableIdRegistry::Clear() noexcept {
    m_categories.clear();
}

} // namespace bof3::core
