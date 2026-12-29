#include <engine/core/checked.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/modding/message_table.hpp>

#include <algorithm>
#include <tuple>
#include <utility>

namespace modding {

using namespace core;

namespace internal {

[[nodiscard]] constexpr bool IsUtf8Cont(u8 b) noexcept {
    constexpr u8 kContMin = 0x80u;
    constexpr u8 kContMax = 0xBFu;
    return b >= kContMin && b <= kContMax;
}

[[nodiscard]] bool IsValidUtf8Seq3(StrView s, usize pos, u8 b0) noexcept {
    constexpr u8 kLead3E0 = 0xE0u;
    constexpr u8 kLead3ED = 0xEDu;
    constexpr u8 kContE0Min = 0xA0u;
    constexpr u8 kContEDMax = 0x9Fu;
    if (pos + 2u >= s.size()) return false;
    const auto b1 = static_cast<u8>(s[pos + 1u]);
    const auto b2 = static_cast<u8>(s[pos + 2u]);
    if (!IsUtf8Cont(b1) || !IsUtf8Cont(b2)) return false;
    if (b0 == kLead3E0 && b1 < kContE0Min) return false;
    if (b0 == kLead3ED && b1 > kContEDMax) return false;
    return true;
}

constexpr usize kUtf8Seq3Bytes = 3u;
constexpr usize kUtf8Seq4Bytes = 4u;

[[nodiscard]] bool IsValidUtf8Seq4(StrView s, usize pos, u8 b0) noexcept {
    constexpr u8 kLead4F0 = 0xF0u;
    constexpr u8 kLead4F4 = 0xF4u;
    constexpr u8 kContF0Min = 0x90u;
    constexpr u8 kContF4Max = 0x8Fu;
    if (pos + (kUtf8Seq4Bytes - 1u) >= s.size()) return false;
    const auto b1 = static_cast<u8>(s[pos + 1u]);
    const auto b2 = static_cast<u8>(s[pos + 2u]);
    const auto b3 = static_cast<u8>(s[pos + (kUtf8Seq4Bytes - 1u)]);
    if (!IsUtf8Cont(b1) || !IsUtf8Cont(b2) || !IsUtf8Cont(b3)) return false;
    if (b0 == kLead4F0 && b1 < kContF0Min) return false;
    if (b0 == kLead4F4 && b1 > kContF4Max) return false;
    return true;
}

[[nodiscard]] usize Utf8SequenceLen(StrView s, usize pos) noexcept {
    constexpr u8 kAsciiMax = 0x7Fu;
    constexpr u8 kLead2Min = 0xC2u;
    constexpr u8 kLead2Max = 0xDFu;
    constexpr u8 kLead3Min = 0xE0u;
    constexpr u8 kLead3Max = 0xEFu;
    constexpr u8 kLead4Min = 0xF0u;
    constexpr u8 kLead4Max = 0xF4u;

    const auto b0 = static_cast<u8>(s[pos]);
    if (b0 == 0u) return 0u;
    if (b0 <= kAsciiMax) return 1u;
    if (b0 >= kLead2Min && b0 <= kLead2Max) {
        return (pos + 1u < s.size() && IsUtf8Cont(static_cast<u8>(s[pos + 1u]))) ? 2u : 0u;
    }
    if (b0 >= kLead3Min && b0 <= kLead3Max) return IsValidUtf8Seq3(s, pos, b0) ? kUtf8Seq3Bytes : 0u;
    if (b0 >= kLead4Min && b0 <= kLead4Max) return IsValidUtf8Seq4(s, pos, b0) ? kUtf8Seq4Bytes : 0u;
    return 0u;
}

[[nodiscard]] bool IsValidUtf8NoNul(StrView s) noexcept {
    usize i = 0u;
    while (i < s.size()) {
        const usize step = Utf8SequenceLen(s, i);
        if (step == 0u) return false;
        i += step;
    }
    return true;
}

struct KeyHistoryEntry {
    Str pack_id{};
    i32 priority = 0;
    bool deleted = false;
};

struct MergeContext {
    core::StringMap<Str> entries{};
    core::StringMap<std::vector<KeyHistoryEntry>> history{};
};

void EraseKeyOrPrefix(MergeContext& ctx, StrView target_key, const Str& pack_id, i32 priority) {
    const Str prefix = Str{target_key} + ".";
    std::vector<Str> to_erase;
    for (const auto& [k, _] : ctx.entries) {
        if (k == target_key || k.starts_with(prefix)) {
            to_erase.push_back(k);
        }
    }
    if (to_erase.empty()) {
        ctx.history[Str{target_key}].push_back(KeyHistoryEntry{pack_id, priority, true});
        return;
    }
    for (const Str& k : to_erase) {
        ctx.entries.erase(k);
        ctx.history[k].push_back(KeyHistoryEntry{pack_id, priority, true});
    }
}

[[nodiscard]] bool IsDeleteMarkerTable(const core::toml::Table& tbl) noexcept {
    if (const auto del = tbl.GetBool("_delete"); del.has_value() && *del) return true;
    if (const auto del = tbl.GetBool("delete"); del.has_value() && *del) return true;
    return false;
}

[[nodiscard]] Str JoinDottedKey(StrView prefix, StrView key) {
    if (prefix.empty()) return Str{key};
    return Str{prefix} + "." + Str{key};
}

[[nodiscard]] Expected<void, Str> ApplyDeleteArray(const core::toml::Array& arr, StrView prefix, const Str& pack_id,
                                                   i32 priority, MergeContext& ctx) {
    for (const core::toml::Value& item : arr) {
        const auto key = item.AsString();
        if (!key.has_value() || key->empty() || !IsValidUtf8NoNul(*key)) {
            return std::unexpected(Str{"_delete array elements must be non-empty valid UTF-8 strings"});
        }
        const Str full = JoinDottedKey(prefix, *key);
        EraseKeyOrPrefix(ctx, full, pack_id, priority);
    }
    return {};
}

[[nodiscard]] Expected<void, Str> MergeLocaleTable(const core::toml::Table& tbl, StrView prefix, const Str& pack_id,
                                                   i32 priority, MergeContext& ctx) {
    if (!prefix.empty() && IsDeleteMarkerTable(tbl)) {
        EraseKeyOrPrefix(ctx, prefix, pack_id, priority);
        return {};
    }
    for (const auto& [k, val] : tbl.entries) {
        if (!IsValidUtf8NoNul(k)) {
            return std::unexpected(Str{"locale key contains invalid UTF-8"});
        }
        if (prefix.empty() && (k == "version" || k == "schema_version" || k == "schema")) {
            const auto ver = val.AsI64();
            if (!ver.has_value() || *ver != 1) {
                return std::unexpected(Str{"unsupported locale schema version; expected 1"});
            }
            continue;
        }
        if (k == "_delete") {
            if (const auto* arr = val.AsArray()) {
                if (auto ok = ApplyDeleteArray(*arr, prefix, pack_id, priority, ctx); !ok) return ok;
                continue;
            }
            if (const auto flag = val.AsBool(); flag.has_value() && *flag && !prefix.empty()) {
                EraseKeyOrPrefix(ctx, prefix, pack_id, priority);
                continue;
            }
            return std::unexpected(Str{"_delete must be a string array or true"});
        }
        if (prefix.empty() && k == "strings") {
            if (const auto* strings_tbl = val.AsTable()) {
                if (auto ok = MergeLocaleTable(*strings_tbl, {}, pack_id, priority, ctx); !ok) return ok;
                continue;
            }
        }
        const Str full_key = JoinDottedKey(prefix, k);
        if (const auto* sub = val.AsTable()) {
            if (auto ok = MergeLocaleTable(*sub, full_key, pack_id, priority, ctx); !ok) return ok;
        } else if (const auto text = val.AsString()) {
            if (!IsValidUtf8NoNul(*text)) {
                return std::unexpected(Str{"locale value for '"} + full_key + "' contains invalid UTF-8");
            }
            ctx.entries.insert_or_assign(full_key, Str{*text});
            ctx.history[full_key].push_back(KeyHistoryEntry{pack_id, priority, false});
        } else if (const auto flag = val.AsBool(); flag.has_value() && !*flag) {
            EraseKeyOrPrefix(ctx, full_key, pack_id, priority);
        } else {
            return std::unexpected(Str{"locale key '"} + full_key + "' must be a UTF-8 string, table, or false");
        }
    }
    return {};
}

[[nodiscard]] std::vector<ConflictDiagnostic> BuildKeyConflicts(const MergeContext& ctx) {
    std::vector<ConflictDiagnostic> out;
    for (const auto& [key, chain] : ctx.history) {
        if (chain.size() < 2u) continue;
        const KeyHistoryEntry& winner = chain.back();
        ConflictDiagnostic diag{};
        diag.key = key;
        diag.winning_pack_id = winner.pack_id;
        diag.winning_priority = winner.priority;
        diag.winning_status = winner.deleted ? LookupStatus::Masked : LookupStatus::Found;
        for (usize i = chain.size() - 1u; i > 0u; --i) {
            const KeyHistoryEntry& prev = chain[i - 1u];
            diag.overridden.push_back(OverriddenClaim{prev.pack_id, prev.priority, prev.deleted});
        }
        out.push_back(std::move(diag));
    }
    std::ranges::sort(out, {}, &ConflictDiagnostic::key);
    return out;
}

} // namespace internal

Expected<u64, Str> MessageTable::ReloadFromTomlLayers(Span<const MessageLayerInput> layers, StrView locale) {
    usize aggregate_bytes = 0u;
    std::vector<usize> order;
    order.reserve(layers.size());
    for (usize i = 0u; i < layers.size(); ++i) {
        const MessageLayerInput& layer = layers[i];
        if (layer.toml_text.size() > kMaxSingleCatalogBytes) {
            return std::unexpected(Str{"locale layer '"} + layer.pack_id +
                                   "' exceeds maximum single-catalog size (16 MiB)");
        }
        const auto next_total = core::CheckedAdd(aggregate_bytes, layer.toml_text.size());
        if (!next_total || *next_total > kMaxAggregateCatalogBytes) {
            return std::unexpected(Str{"locale catalogs exceed maximum aggregate size (64 MiB)"});
        }
        aggregate_bytes = *next_total;
        order.push_back(i);
    }

    std::ranges::stable_sort(order, [&](usize a, usize b) {
        const MessageLayerInput& la = layers[a];
        const MessageLayerInput& lb = layers[b];
        return std::tuple{static_cast<u8>(la.source), la.priority, a} <
               std::tuple{static_cast<u8>(lb.source), lb.priority, b};
    });

    internal::MergeContext ctx{};
    for (const usize idx : order) {
        const MessageLayerInput& layer = layers[idx];
        if (layer.toml_text.empty()) continue;
        if (!internal::IsValidUtf8NoNul(layer.toml_text)) {
            return std::unexpected(Str{"locale layer '"} + layer.pack_id + "' contains invalid UTF-8");
        }
        auto parsed = core::toml::ParseText(layer.toml_text);
        if (!parsed) {
            return std::unexpected(Str{"locale layer '"} + layer.pack_id + "' TOML parse error: " + parsed.error());
        }
        if (auto merged = internal::MergeLocaleTable(*parsed, {}, layer.pack_id, layer.priority, ctx); !merged) {
            return std::unexpected(Str{"locale layer '"} + layer.pack_id + "': " + merged.error());
        }
    }
    return PublishEntries(std::move(ctx.entries), Str{locale}, internal::BuildKeyConflicts(ctx));
}

Expected<u64, Str> MessageTable::ReloadFromTomlTexts(Span<const StrView> toml_layers, StrView locale) {
    std::vector<MessageLayerInput> inputs;
    inputs.reserve(toml_layers.size());
    constexpr i32 kLayerPriorityStep = 10;
    for (usize i = 0u; i < toml_layers.size(); ++i) {
        inputs.push_back(MessageLayerInput{
            Str{"layer_"} + std::to_string(i),
            static_cast<i32>(i + 1u) * kLayerPriorityStep,
            toml_layers[i],
        });
    }
    return ReloadFromTomlLayers(inputs, locale);
}

} // namespace modding
