#include <engine/client/render/shader_library.hpp>
#include <engine/core/asset_store.hpp>
#include <engine/core/toml/toml.hpp>
#include <engine/core/utf8.hpp>
#include <engine/core/vfs/text.hpp>
#include <engine/platform/fs/files.hpp>

#include "embedded_shaders.hpp"

#include <algorithm>
#include <ankerl/unordered_dense.h>
#include <array>
#include <cmath>
#include <filesystem>
#include <stdexcept>
#include <utility>
#include <vector>

namespace client {

namespace {

namespace fs = std::filesystem;

using core::byte;

constexpr StrView kSemanticVfsShaderPrefix = "assets/shaders/";
constexpr StrView kLegacyVfsShaderPrefix = "shaders/";
constexpr std::array<StrView, 7u> kBuiltInPostAnchors{
    "scene_hdr", "before_bloom", "after_bloom", "before_tonemap", "after_tonemap", "before_ui", "present",
};

void SetErr(Str* error_out, Str msg) {
    if (error_out != nullptr) *error_out = std::move(msg);
}

[[nodiscard]] bool TryReadVfsAtPath(const io::Vfs& vfs, const Str& vfs_path, ShaderResolveResult& out) {
    auto text = io::ReadText(vfs, vfs_path, kMaxShaderOverrideBytes);
    if (!text) return false;
    out.source = std::move(*text);
    out.path = vfs_path;
    out.overridden = true;
    return true;
}

[[nodiscard]] bool TryReadDevOverrideFile(const fs::path& candidate, StrView key, ShaderResolveResult& out,
                                          Str* error_out) {
    std::error_code ec;
    if (!fs::exists(candidate, ec) || ec || !fs::is_regular_file(candidate, ec) || ec) return false;
    try {
        out.source = platform::ReadFile(candidate, kMaxShaderOverrideBytes);
        out.path = core::PathToUtf8(candidate);
        out.overridden = true;
        return true;
    } catch (const std::exception& e) {
        SetErr(error_out, Str("shader override read failed for ") + Str(key) + ": " + e.what());
        return false;
    }
}

[[nodiscard]] bool TryReadDevOverride(const ShaderResolveRequest& request, ShaderResolveResult& out, Str* error_out) {
    if (request.dev_override_dir.empty() || !core::IsSafeConfinedRelativeRef(request.key)) return false;
    const fs::path root = core::PathFromUtf8(request.dev_override_dir);
    // Prefer an explicit .slang override if present so --shader-dir enables live Slang hot-reload.
    if (!request.key.ends_with(".slang")) {
        const Str slang_key = Str(request.key) + ".slang";
        if (TryReadDevOverrideFile(root / slang_key, slang_key, out, error_out)) return true;
        if (error_out != nullptr && !error_out->empty()) return false;
        if (TryReadDevOverrideFile(root / "slang" / slang_key, slang_key, out, error_out)) return true;
        if (error_out != nullptr && !error_out->empty()) return false;
    }
    return TryReadDevOverrideFile(root / request.key, request.key, out, error_out);
}

[[nodiscard]] bool TryReadVfsOverride(const ShaderResolveRequest& request, ShaderResolveResult& out) {
    if (request.vfs == nullptr || !core::IsSafeConfinedRelativeRef(request.key)) return false;
    // Probe canonical assets/shaders/<id> first, falling back cleanly to legacy shaders/<id>.
    if (TryReadVfsAtPath(*request.vfs, Str(kSemanticVfsShaderPrefix) + Str(request.key), out)) return true;
    return TryReadVfsAtPath(*request.vfs, Str(kLegacyVfsShaderPrefix) + Str(request.key), out);
}

[[nodiscard]] bool AnchorAllowed(StrView anchor, Span<const StrView> extra_anchors) noexcept {
    if (IsKnownPostPassAnchor(anchor)) return true;
    return std::ranges::any_of(extra_anchors, [anchor](StrView extra) noexcept { return extra == anchor; });
}

[[nodiscard]] Opt<f32> ReadPassFloat(const core::toml::Table& tbl, StrView key) noexcept {
    if (const auto f = tbl.GetF64(key); f && std::isfinite(*f)) return static_cast<f32>(*f);
    if (const auto i = tbl.GetI64(key)) return static_cast<f32>(*i);
    return std::nullopt;
}

[[nodiscard]] Expected<PostPassEntry, PostPassValidationError> ParsePassEntry(const core::toml::Table& tbl,
                                                                              Str* error_out) {
    const auto id = tbl.GetString("id");
    if (!id || id->empty() || !core::IsSafeConfinedRelativeRef(*id)) {
        SetErr(error_out, "post_pass entry missing valid id");
        return std::unexpected(PostPassValidationError::InvalidPassId);
    }
    const auto shader = tbl.GetString("shader");
    if (!shader || shader->empty() || !core::IsSafeConfinedRelativeRef(*shader)) {
        SetErr(error_out, Str("post_pass '") + Str(*id) + "' has invalid shader path");
        return std::unexpected(PostPassValidationError::InvalidShaderPath);
    }
    const auto anchor = tbl.GetString("anchor").has_value() ? tbl.GetString("anchor") : tbl.GetString("after");
    if (!anchor || anchor->empty()) {
        SetErr(error_out, Str("post_pass '") + Str(*id) + "' missing anchor/after");
        return std::unexpected(PostPassValidationError::MissingAnchor);
    }

    PostPassEntry entry{};
    entry.id = Str(*id);
    entry.shader = Str(*shader);
    entry.anchor = Str(*anchor);
    if (const auto before = tbl.GetString("before"); before && !before->empty()) entry.before = Str(*before);

    if (tbl.find("budget_ms") != nullptr) {
        const auto ms = ReadPassFloat(tbl, "budget_ms");
        if (!ms || *ms < 0.0f || *ms > kMaxSinglePostPassBudgetMs) {
            SetErr(error_out, Str("post_pass '") + entry.id + "' exceeds single-pass budget_ms");
            return std::unexpected(PostPassValidationError::BudgetExceeded);
        }
        entry.budget_ms = *ms;
    }
    if (tbl.find("render_targets") != nullptr) {
        const auto rts = tbl.GetI64("render_targets");
        if (!rts || *rts < 1 || std::cmp_greater(*rts, kMaxPostPassRenderTargets)) {
            SetErr(error_out, Str("post_pass '") + entry.id + "' exceeds render_targets budget");
            return std::unexpected(PostPassValidationError::BudgetExceeded);
        }
        entry.render_targets = static_cast<u32>(*rts);
    }
    return entry;
}

[[nodiscard]] Expected<std::vector<PostPassEntry>, PostPassValidationError>
SortAndValidatePostPassGraph(const std::vector<PostPassEntry>& passes, Span<const StrView> extra_anchors,
                             Str* error_out) {
    ankerl::unordered_dense::map<StrView, usize> index_by_id;
    index_by_id.reserve(passes.size());
    for (usize i = 0u; i < passes.size(); ++i) {
        if (!index_by_id.emplace(passes[i].id, i).second) {
            SetErr(error_out, Str("duplicate post_pass id: ") + passes[i].id);
            return std::unexpected(PostPassValidationError::DuplicatePassId);
        }
    }

    std::vector<std::vector<usize>> edges(passes.size());
    std::vector<usize> indegree(passes.size(), 0u);
    for (usize i = 0u; i < passes.size(); ++i) {
        const auto& p = passes[i];
        if (const auto it = index_by_id.find(p.anchor); it != index_by_id.end()) {
            if (it->second == i) {
                SetErr(error_out, Str("post_pass self-cycle on ") + p.id);
                return std::unexpected(PostPassValidationError::DependencyCycle);
            }
            edges[it->second].push_back(i);
            ++indegree[i];
        } else if (!AnchorAllowed(p.anchor, extra_anchors)) {
            SetErr(error_out, Str("unknown post_pass anchor: ") + p.anchor);
            return std::unexpected(PostPassValidationError::MissingAnchor);
        }

        if (!p.before.empty()) {
            if (const auto it = index_by_id.find(p.before); it != index_by_id.end()) {
                if (it->second == i) {
                    SetErr(error_out, Str("post_pass self-cycle on ") + p.id);
                    return std::unexpected(PostPassValidationError::DependencyCycle);
                }
                edges[i].push_back(it->second);
                ++indegree[it->second];
            } else if (!AnchorAllowed(p.before, extra_anchors)) {
                SetErr(error_out, Str("unknown post_pass before anchor: ") + p.before);
                return std::unexpected(PostPassValidationError::MissingAnchor);
            }
        }
    }

    std::vector<usize> ready;
    for (usize i = 0u; i < passes.size(); ++i) {
        if (indegree[i] == 0u) ready.push_back(i);
    }
    std::vector<PostPassEntry> ordered;
    ordered.reserve(passes.size());
    for (usize cursor = 0u; cursor < ready.size(); ++cursor) {
        const usize u = ready[cursor];
        ordered.push_back(passes[u]);
        for (const usize v : edges[u]) {
            if (--indegree[v] == 0u) ready.push_back(v);
        }
    }
    if (ordered.size() != passes.size()) {
        SetErr(error_out, "post_pass dependency cycle detected");
        return std::unexpected(PostPassValidationError::DependencyCycle);
    }
    return ordered;
}

[[nodiscard]] bool ShaderAvailableInMountOrEmbedded(const io::Vfs& vfs, io::Vfs::mount_id manifest_mount,
                                                    StrView shader_key) {
    for (const StrView prefix : {kSemanticVfsShaderPrefix, kLegacyVfsShaderPrefix}) {
        const auto res = vfs.Resolve(Str(prefix) + Str(shader_key));
        if (res && !res->info.directory && res->mount == manifest_mount) return true;
    }
    return FindEmbeddedShader(shader_key).has_value();
}

} // namespace

Opt<StrView> FindEmbeddedShader(StrView key) noexcept {
    const auto shaders = std::span{embedded_shaders::kAllShaders};
    const auto it = std::ranges::find_if(shaders, [key](const auto& entry) { return entry.key == key; });
    if (it == shaders.end()) return std::nullopt;
    return it->source;
}

usize EmbeddedShaderCount() noexcept {
    return embedded_shaders::kAllShaders.size();
}

bool ResolveShaderSource(const ShaderResolveRequest& request, ShaderResolveResult& out, Str* error_out) {
    out.path = Str(request.key);
    out.source.assign(request.fallback_source.data(), request.fallback_source.size());
    out.overridden = false;

    Str dev_error;
    if (TryReadDevOverride(request, out, &dev_error)) return true;
    if (!dev_error.empty()) {
        if (error_out != nullptr) *error_out = std::move(dev_error);
        return false;
    }
    if (TryReadVfsOverride(request, out)) return true;
    return true;
}

bool IsKnownPostPassAnchor(StrView anchor) noexcept {
    return std::ranges::any_of(kBuiltInPostAnchors, [anchor](StrView known) noexcept { return known == anchor; });
}

Expected<PostPassManifest, PostPassValidationError>
ParseAndValidatePostPassToml(StrView toml_text, Span<const StrView> extra_anchors, Str* error_out) {
    auto parsed = core::toml::ParseText(toml_text);
    if (!parsed) {
        SetErr(error_out, parsed.error());
        return std::unexpected(PostPassValidationError::ParseFailed);
    }

    const auto* passes_arr = parsed->GetArray("passes");
    if (passes_arr == nullptr) {
        SetErr(error_out, "post_pass manifest missing [[passes]] array");
        return std::unexpected(PostPassValidationError::ParseFailed);
    }
    if (passes_arr->size() > kMaxPostPassCount) {
        SetErr(error_out, "post_pass manifest exceeds maximum pass count");
        return std::unexpected(PostPassValidationError::BudgetExceeded);
    }

    std::vector<PostPassEntry> passes;
    passes.reserve(passes_arr->size());
    f32 total_ms = 0.0f;
    u32 total_rts = 0u;
    for (const auto& elem : *passes_arr) {
        const auto* tbl = elem.AsTable();
        if (tbl == nullptr) {
            SetErr(error_out, "post_pass entry must be a table");
            return std::unexpected(PostPassValidationError::ParseFailed);
        }
        auto entry = ParsePassEntry(*tbl, error_out);
        if (!entry) return std::unexpected(entry.error());
        total_ms += entry->budget_ms;
        total_rts += entry->render_targets;
        if (total_ms > kMaxPostPassTotalBudgetMs || total_rts > kMaxPostPassRenderTargets) {
            SetErr(error_out, "post_pass manifest exceeds aggregate GPU budget");
            return std::unexpected(PostPassValidationError::BudgetExceeded);
        }
        passes.push_back(std::move(*entry));
    }

    auto ordered = SortAndValidatePostPassGraph(passes, extra_anchors, error_out);
    if (!ordered) return std::unexpected(ordered.error());

    PostPassManifest manifest{};
    manifest.ordered_passes = std::move(*ordered);
    manifest.total_budget_ms = total_ms;
    manifest.total_render_targets = total_rts;
    return manifest;
}

Expected<PostPassManifest, PostPassValidationError>
LoadValidatedPostPassManifest(const io::Vfs& vfs, StrView key, Span<const StrView> extra_anchors, Str* error_out) {
    if (!core::IsSafeConfinedRelativeRef(key)) {
        SetErr(error_out, "invalid post_pass manifest key");
        return std::unexpected(PostPassValidationError::InvalidShaderPath);
    }

    Str resolved_path;
    io::Vfs::mount_id manifest_mount = 0u;
    for (const StrView prefix : {kSemanticVfsShaderPrefix, kLegacyVfsShaderPrefix}) {
        const Str candidate = Str(prefix) + Str(key);
        const auto res = vfs.Resolve(candidate);
        if (res && !res->info.directory) {
            resolved_path = candidate;
            manifest_mount = res->mount;
            break;
        }
    }
    if (resolved_path.empty()) return std::unexpected(PostPassValidationError::NotFound);

    ShaderResolveResult raw{};
    if (!TryReadVfsAtPath(vfs, resolved_path, raw)) {
        SetErr(error_out, Str("failed to read post_pass manifest ") + resolved_path);
        return std::unexpected(PostPassValidationError::IoFailed);
    }

    auto manifest = ParseAndValidatePostPassToml(raw.source, extra_anchors, error_out);
    if (!manifest) return std::unexpected(manifest.error());
    for (const auto& pass : manifest->ordered_passes) {
        if (!ShaderAvailableInMountOrEmbedded(vfs, manifest_mount, pass.shader)) {
            SetErr(error_out, Str("post_pass shader missing from winning mount: ") + pass.shader);
            return std::unexpected(PostPassValidationError::InvalidShaderPath);
        }
    }
    manifest->path = std::move(resolved_path);
    return manifest;
}

} // namespace client
