#include <engine/core/asset_store.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/toml/toml.hpp>

#include "updater_internal.hpp"

#include <algorithm>
#include <format>
#include <utility>

namespace client::updater {
namespace {

using core::c8;
using core::Expected;
using core::i32;
using core::i64;
using core::IsAsciiDigit;
using core::Opt;
using core::Span;
using core::Str;
using core::StrView;
using core::ToLowerAscii;
using core::TrimAscii;
using core::u32;
using core::u64;
using core::usize;

constexpr usize kMaxComponentPathChars = 512u;
constexpr usize kMaxComponentIdChars = 64u;
constexpr usize kDotSlashLen = 2u;

[[nodiscard]] Str NormalizeSlashes(StrView path) {
    Str out{path};
    std::ranges::replace(out, '\\', '/');
    while (out.starts_with("./")) out.erase(0u, kDotSlashLen);
    return out;
}

[[nodiscard]] bool IsValidComponentId(StrView id) noexcept {
    if (id.empty() || id.size() > kMaxComponentIdChars || id.find("..") != StrView::npos) return false;
    return std::ranges::all_of(id, [](c8 ch) noexcept {
        return (ch >= 'a' && ch <= 'z') || IsAsciiDigit(ch) || ch == '-' || ch == '_' || ch == '.';
    });
}

[[nodiscard]] Expected<Str, Str> ReadRequiredTomlString(const core::toml::Table& table, StrView key) {
    const auto val = table.GetString(key);
    if (!val || val->empty()) {
        return std::unexpected(std::format("component field '{}' must be a non-empty string", key));
    }
    return Str{*val};
}

[[nodiscard]] Expected<void, Str> ValidateComponentDestination(const ComponentEntry& entry) {
    if (entry.is_archive && entry.destination.empty()) return {};
    if (entry.destination.size() > kMaxComponentPathChars || !core::IsSafeConfinedRelativeRef(entry.destination)) {
        return std::unexpected(std::format("component '{}' has unsafe destination '{}'", entry.id, entry.destination));
    }
    if (entry.kind == ComponentKind::Mod) {
        const Str lower_dest = ToLowerAscii(entry.destination);
        const bool ok_ext = lower_dest.ends_with(".zip") || lower_dest.ends_with(".pk4");
        if (entry.destination.find_first_of("/\\") != Str::npos || !ok_ext) {
            return std::unexpected(
                std::format("mod component '{}' destination must be a .zip or legacy .pk4 filename", entry.id));
        }
    }
    return {};
}

[[nodiscard]] Expected<void, Str> ParseOptionalComponentFields(const core::toml::Table& table, ComponentEntry& entry) {
    if (const auto target = table.GetString("target")) entry.target = ToLowerAscii(TrimAscii(*target));
    if (const core::toml::Value* abi_val = table.find("abi_version"); abi_val != nullptr) {
        const auto abi = abi_val->AsI64();
        if (!abi || *abi <= 0 || !std::in_range<u32>(*abi)) {
            return std::unexpected(std::format("component '{}' has invalid abi_version", entry.id));
        }
        entry.abi_version = static_cast<u32>(*abi);
    }
    if (entry.kind == ComponentKind::GameModule && !entry.abi_version.has_value()) {
        return std::unexpected(std::format("game_module component '{}' must specify abi_version", entry.id));
    }
    if (const core::toml::Value* size_val = table.find("size"); size_val != nullptr) {
        const auto sz = size_val->AsI64();
        if (!sz || *sz < 0) return std::unexpected(std::format("component '{}' has invalid size", entry.id));
        entry.size = static_cast<u64>(*sz);
    }
    if (const auto arch = table.GetBool("archive")) entry.is_archive = *arch;
    if (const auto dest = table.GetString("destination")) {
        entry.destination = NormalizeSlashes(*dest);
    } else if (entry.kind == ComponentKind::Mod) {
        entry.destination = entry.id + ".zip";
    }
    return ValidateComponentDestination(entry);
}

[[nodiscard]] Expected<ComponentEntry, Str> ParseComponentEntry(const core::toml::Table& table,
                                                                bool allow_custom_source) {
    ComponentEntry entry{};
    auto id = ReadRequiredTomlString(table, "id");
    if (!id) return std::unexpected(std::move(id.error()));
    if (!IsValidComponentId(*id)) return std::unexpected(std::format("invalid component id '{}'", *id));
    entry.id = std::move(*id);

    auto kind_str = ReadRequiredTomlString(table, "kind");
    if (!kind_str) return std::unexpected(std::move(kind_str.error()));
    const auto kind = ParseComponentKind(*kind_str);
    if (!kind) return std::unexpected(std::format("unknown component kind '{}'", *kind_str));
    entry.kind = *kind;

    auto version = ReadRequiredTomlString(table, "version");
    auto url = ReadRequiredTomlString(table, "url");
    auto sha = ReadRequiredTomlString(table, "sha256");
    if (!version) return std::unexpected(std::move(version.error()));
    if (!url) return std::unexpected(std::move(url.error()));
    if (!sha) return std::unexpected(std::move(sha.error()));
    if (!IsAllowedUpdateUrl(*url, allow_custom_source)) {
        return std::unexpected(std::format("component '{}' url is not allowed: '{}'", entry.id, *url));
    }
    if (!IsValidSha256Hex(*sha)) {
        return std::unexpected(std::format("component '{}' has invalid sha256 digest", entry.id));
    }
    entry.version = std::move(*version);
    entry.url = std::move(*url);
    entry.sha256 = ToLowerAscii(*sha);
    if (auto opt_res = ParseOptionalComponentFields(table, entry); !opt_res) {
        return std::unexpected(std::move(opt_res.error()));
    }
    return entry;
}

[[nodiscard]] bool MatchesComponentFilter(const ComponentEntry& entry, StrView lower_target,
                                          Span<const StrView> selected_ids,
                                          Span<const ComponentKind> selected_kinds) noexcept {
    if (!entry.target.empty() && entry.target != "any" && entry.target != lower_target) return false;
    if (!selected_ids.empty() && std::ranges::find(selected_ids, StrView{entry.id}) == selected_ids.end()) return false;
    if (!selected_kinds.empty() && std::ranges::find(selected_kinds, entry.kind) == selected_kinds.end()) return false;
    return true;
}

} // namespace

Opt<ComponentKind> ParseComponentKind(StrView text) noexcept {
    const Str lower = ToLowerAscii(TrimAscii(text));
    if (lower == "engine") return ComponentKind::Engine;
    if (lower == "game_module" || lower == "game-module" || lower == "module") return ComponentKind::GameModule;
    if (lower == "assets" || lower == "asset") return ComponentKind::Assets;
    if (lower == "mod" || lower == "pack") return ComponentKind::Mod;
    return std::nullopt;
}

Expected<ComponentManifest, Str> ParseComponentManifestToml(StrView toml_text, bool allow_custom_source) {
    auto parsed = core::toml::ParseText(toml_text);
    if (!parsed) return std::unexpected(std::format("component manifest TOML error: {}", parsed.error()));

    ComponentManifest out{};
    if (const auto schema = parsed->GetI64("schema")) {
        if (*schema != static_cast<i64>(kComponentSchemaVersion)) {
            return std::unexpected(std::format("unsupported component manifest schema {}", *schema));
        }
        out.schema = static_cast<i32>(*schema);
    }
    if (const auto channel = parsed->GetString("channel")) out.channel = ToLowerAscii(TrimAscii(*channel));

    const core::toml::Array* components = parsed->GetArray("components");
    if (components == nullptr) return out;

    out.components.reserve(components->size());
    for (const core::toml::Value& item : *components) {
        const core::toml::Table* tbl = item.AsTable();
        if (tbl == nullptr) return std::unexpected(Str{"component entry must be a TOML table"});
        auto entry = ParseComponentEntry(*tbl, allow_custom_source);
        if (!entry) return std::unexpected(std::move(entry.error()));
        out.components.push_back(std::move(*entry));
    }
    return out;
}

ComponentUpdatePlan PlanComponentUpdates(const ComponentManifest& manifest, Span<const InstalledComponent> installed,
                                         StrView target_triple, Span<const StrView> selected_ids,
                                         Span<const ComponentKind> selected_kinds, Opt<u32> expected_abi_version,
                                         bool allow_custom_source) {
    ComponentUpdatePlan plan{.ok = true, .error = {}, .items = {}};
    const Str lower_target = ToLowerAscii(TrimAscii(target_triple));

    for (const ComponentEntry& entry : manifest.components) {
        if (!MatchesComponentFilter(entry, lower_target, selected_ids, selected_kinds)) continue;
        if (!IsAllowedUpdateUrl(entry.url, allow_custom_source)) {
            return {.ok = false,
                    .error = std::format("component '{}' url is not allowed: '{}'", entry.id, entry.url),
                    .items = {}};
        }
        if (entry.kind == ComponentKind::GameModule) {
            if (!entry.abi_version.has_value()) {
                return {.ok = false,
                        .error = std::format("game_module '{}' is missing required abi_version", entry.id),
                        .items = {}};
            }
            if (expected_abi_version.has_value() && *entry.abi_version != *expected_abi_version) {
                return {.ok = false,
                        .error = std::format("game_module '{}' abi_version {} is incompatible with expected {}",
                                             entry.id, *entry.abi_version, *expected_abi_version),
                        .items = {}};
            }
        }
        const auto existing = std::ranges::find(installed, entry.id, &InstalledComponent::id);
        if (existing == installed.end()) {
            plan.items.push_back({.entry = entry, .action = ComponentPlanAction::Install, .installed_version = {}});
            continue;
        }
        const i32 cmp = CompareVersions(entry.version, existing->version);
        if (cmp < 0) continue;
        if (cmp == 0 && ConstantTimeSha256HexEqual(existing->sha256, entry.sha256)) continue;
        const ComponentPlanAction action = cmp > 0 ? ComponentPlanAction::Upgrade : ComponentPlanAction::Repair;
        plan.items.push_back({.entry = entry, .action = action, .installed_version = existing->version});
    }
    return plan;
}

} // namespace client::updater
