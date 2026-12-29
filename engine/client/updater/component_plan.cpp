#include <engine/core/asset_store.hpp>
#include <engine/core/strings.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/utf8.hpp>

#include "updater_internal.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <format>
#include <system_error>
#include <utility>
#include <vector>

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
constexpr core::u8 kMinPrintableAscii = 0x20u;

constexpr std::array<StrView, 12u> kProtectedUserDataRoots{{
    "saves",
    "states",
    "mods",
    "mod-storage",
    "guides",
    "cache",
    "crashes",
    "config",
    "settings.toml",
    "input.toml",
    "logs",
    "registry",
}};

[[nodiscard]] Str NormalizeSlashes(StrView path) {
    Str out{path};
    std::ranges::replace(out, '\\', '/');
    while (out.starts_with("./")) out.erase(0u, kDotSlashLen);
    return out;
}

[[nodiscard]] bool HasControlOrNulChars(StrView text) noexcept {
    return std::ranges::any_of(text, [](c8 ch) noexcept { return static_cast<core::u8>(ch) < kMinPrintableAscii; });
}

[[nodiscard]] bool ContainsTraversalSegment(StrView path) noexcept {
    usize pos = 0u;
    while (pos <= path.size()) {
        const usize sep = path.find_first_of("/\\", pos);
        const StrView seg = sep == StrView::npos ? path.substr(pos) : path.substr(pos, sep - pos);
        if (seg == "..") return true;
        if (sep == StrView::npos) break;
        pos = sep + 1u;
    }
    return false;
}

[[nodiscard]] bool IsAbsoluteComponentPath(StrView path) noexcept {
    if (path.empty()) return false;
    if (path.front() == '/' || path.front() == '\\') return true;
    return path.size() >= kDotSlashLen && core::IsAsciiAlpha(path[0]) && path[1] == ':';
}

[[nodiscard]] Expected<Str, Str> ValidateSwapOwnedPath(StrView raw_path, StrView list_name) {
    if (raw_path.empty()) {
        return std::unexpected(std::format("swap {} contains an empty path", list_name));
    }
    if (HasControlOrNulChars(raw_path)) {
        return std::unexpected(std::format("swap {} contains invalid control characters", list_name));
    }
    if (IsAbsoluteComponentPath(raw_path)) {
        return std::unexpected(std::format("swap {} rejects absolute path '{}'", list_name, raw_path));
    }
    if (ContainsTraversalSegment(raw_path)) {
        return std::unexpected(std::format("swap {} rejects path traversal '{}'", list_name, raw_path));
    }
    Str normalized = NormalizeSlashes(raw_path);
    if (normalized.empty() || normalized == "." || IsAbsoluteComponentPath(normalized)) {
        return std::unexpected(std::format("swap {} contains invalid relative path '{}'", list_name, raw_path));
    }
    if (IsProtectedUserDataPath(normalized)) {
        return std::unexpected(std::format("swap {} refuses protected user-data path '{}'", list_name, raw_path));
    }
    return normalized;
}

[[nodiscard]] Expected<std::filesystem::path, Str> ValidateSwapRootDir(StrView raw_dir, StrView label) {
    const StrView trimmed = TrimAscii(raw_dir);
    if (trimmed.empty()) {
        return std::unexpected(std::format("swap {} is empty", label));
    }
    if (HasControlOrNulChars(trimmed) || ContainsTraversalSegment(trimmed)) {
        return std::unexpected(std::format("swap {} '{}' is unsafe", label, trimmed));
    }
    return core::PathFromUtf8(trimmed);
}

[[nodiscard]] Expected<void, Str> CopyFileCreatingParents(const std::filesystem::path& src,
                                                          const std::filesystem::path& dst) {
    std::error_code ec;
    if (const std::filesystem::path parent = dst.parent_path(); !parent.empty()) {
        std::filesystem::create_directories(parent, ec);
        if (ec) {
            return std::unexpected(std::format("failed to create directory '{}': {}", parent.string(), ec.message()));
        }
    }
    std::filesystem::copy_file(src, dst, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec) {
        return std::unexpected(
            std::format("failed to copy '{}' to '{}': {}", src.string(), dst.string(), ec.message()));
    }
    return {};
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

bool IsProtectedUserDataPath(StrView rel_path) noexcept {
    StrView view = TrimAscii(rel_path);
    while (!view.empty()) {
        if (view.front() == '/' || view.front() == '\\') {
            view.remove_prefix(1u);
            continue;
        }
        if (view.starts_with("./") || view.starts_with(".\\")) {
            view.remove_prefix(kDotSlashLen);
            continue;
        }
        break;
    }
    if (view.empty()) return false;
    const usize sep = view.find_first_of("/\\");
    const StrView first_segment = sep == StrView::npos ? view : view.substr(0u, sep);
    if (first_segment.empty()) return false;
    return std::ranges::any_of(kProtectedUserDataRoots,
                               [&](StrView root) noexcept { return core::EqualsIgnoreCaseAscii(first_segment, root); });
}

Expected<ProtectedSwapResult, Str> ExecuteProtectedUpdateSwap(StrView install_dir, StrView staging_dir,
                                                              StrView backup_dir, Span<const Str> owned_files,
                                                              Span<const Str> previous_owned_files,
                                                              bool inject_fail_after_backup) {
    const auto install_root = ValidateSwapRootDir(install_dir, "install_dir");
    if (!install_root) return std::unexpected(install_root.error());
    const auto staging_root = ValidateSwapRootDir(staging_dir, "staging_dir");
    if (!staging_root) return std::unexpected(staging_root.error());
    const auto backup_root = ValidateSwapRootDir(backup_dir, "backup_dir");
    if (!backup_root) return std::unexpected(backup_root.error());

    std::vector<Str> norm_owned;
    norm_owned.reserve(owned_files.size());
    for (const Str& rel : owned_files) {
        auto clean = ValidateSwapOwnedPath(rel, "owned_files");
        if (!clean) return std::unexpected(std::move(clean.error()));
        const std::filesystem::path staged_file = *staging_root / core::PathFromUtf8(*clean);
        std::error_code ec;
        if (!std::filesystem::is_regular_file(staged_file, ec)) {
            return std::unexpected(std::format("staged file missing for '{}'", *clean));
        }
        norm_owned.push_back(std::move(*clean));
    }

    std::vector<Str> norm_previous;
    norm_previous.reserve(previous_owned_files.size());
    for (const Str& rel : previous_owned_files) {
        auto clean = ValidateSwapOwnedPath(rel, "previous_owned_files");
        if (!clean) return std::unexpected(std::move(clean.error()));
        norm_previous.push_back(std::move(*clean));
    }

    std::error_code ec;
    std::filesystem::create_directories(*install_root, ec);
    if (ec) return std::unexpected(std::format("failed to create install_dir: {}", ec.message()));
    std::filesystem::remove_all(*backup_root, ec);
    ec.clear();
    std::filesystem::create_directories(*backup_root, ec);
    if (ec) return std::unexpected(std::format("failed to create backup_dir: {}", ec.message()));

    std::vector<Str> backed_up;
    backed_up.reserve(norm_owned.size() + norm_previous.size());
    std::vector<Str> newly_created;
    newly_created.reserve(norm_owned.size());

    auto already_backed_up = [&](StrView rel) noexcept {
        return std::ranges::any_of(backed_up, [&](const Str& item) noexcept { return item == rel; });
    };

    for (const Str& rel : norm_owned) {
        const std::filesystem::path installed_path = *install_root / core::PathFromUtf8(rel);
        if (std::filesystem::exists(installed_path, ec)) {
            if (!already_backed_up(rel)) {
                const std::filesystem::path bak = *backup_root / core::PathFromUtf8(rel);
                if (auto res = CopyFileCreatingParents(installed_path, bak); !res) {
                    return std::unexpected(std::move(res.error()));
                }
                backed_up.push_back(rel);
            }
        } else {
            newly_created.push_back(rel);
        }
    }

    std::vector<Str> stale_files;
    stale_files.reserve(norm_previous.size());
    for (const Str& rel : norm_previous) {
        const bool still_owned = std::ranges::any_of(norm_owned, [&](const Str& cur) noexcept { return cur == rel; });
        if (still_owned) continue;
        stale_files.push_back(rel);
        const std::filesystem::path installed_path = *install_root / core::PathFromUtf8(rel);
        if (std::filesystem::exists(installed_path, ec) && !already_backed_up(rel)) {
            const std::filesystem::path bak = *backup_root / core::PathFromUtf8(rel);
            if (auto res = CopyFileCreatingParents(installed_path, bak); !res) {
                return std::unexpected(std::move(res.error()));
            }
            backed_up.push_back(rel);
        }
    }

    auto rollback = [&](Str reason) -> Expected<ProtectedSwapResult, Str> {
        for (const Str& rel : backed_up) {
            const std::filesystem::path bak = *backup_root / core::PathFromUtf8(rel);
            const std::filesystem::path dst = *install_root / core::PathFromUtf8(rel);
            if (auto res = CopyFileCreatingParents(bak, dst); !res) {
                return std::unexpected(std::format("rollback failed after '{}': {}", reason, res.error()));
            }
        }
        for (const Str& rel : newly_created) {
            const std::filesystem::path dst = *install_root / core::PathFromUtf8(rel);
            std::error_code rm_ec;
            std::filesystem::remove(dst, rm_ec);
        }
        return ProtectedSwapResult{
            .committed = false,
            .rolled_back = true,
            .removed_stale_files = 0u,
            .error = std::move(reason),
        };
    };

    for (const Str& rel : norm_owned) {
        const std::filesystem::path src = *staging_root / core::PathFromUtf8(rel);
        const std::filesystem::path dst = *install_root / core::PathFromUtf8(rel);
        if (auto res = CopyFileCreatingParents(src, dst); !res) {
            return rollback(std::move(res.error()));
        }
        if (inject_fail_after_backup) {
            return rollback(Str{"injected mid-swap failure after backup"});
        }
    }
    if (inject_fail_after_backup) {
        return rollback(Str{"injected mid-swap failure after backup"});
    }

    usize removed_stale = 0u;
    for (const Str& rel : stale_files) {
        if (IsProtectedUserDataPath(rel)) continue;
        const std::filesystem::path dst = *install_root / core::PathFromUtf8(rel);
        std::error_code rm_ec;
        if (std::filesystem::exists(dst, rm_ec)) {
            if (!std::filesystem::remove(dst, rm_ec) || rm_ec) {
                return rollback(std::format("failed to remove stale file '{}': {}", rel, rm_ec.message()));
            }
            ++removed_stale;
        }
    }

    return ProtectedSwapResult{
        .committed = true,
        .rolled_back = false,
        .removed_stale_files = removed_stale,
        .error = {},
    };
}

} // namespace client::updater
